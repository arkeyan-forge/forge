#include "host/glyph_draw.h"
#include "host/embedded_fonts.h"
#include <stb_truetype.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace glyphs::draw
{
    namespace
    {
        stbtt_fontinfo g_font; // Bungee, built into the executable
        bool g_fontLoaded = false;
        std::array<std::string, KeyCount> g_keys; // what each keycap shows
        Look g_look = Look::Classic;

        bool IsPlayStation(Style style) { return style == Style::PlayStation || style == Style::PlayStation3; }

        // --- Drawing: signed distances in pixels, coverage-blended into a premultiplied float canvas. --------------------

        struct Color
        {
            float r, g, b, a = 1.0f;
        };
        Color Rgb(int r, int g, int b, float a = 1.0f) { return { r / 255.0f, g / 255.0f, b / 255.0f, a }; }
        Color Mix(Color x, Color y, float t)
        {
            t = std::clamp(t, 0.0f, 1.0f);
            return { x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, x.a + (y.a - x.a) * t };
        }

        struct Canvas
        {
            uint32_t width, height;
            std::vector<float> pixels; // premultiplied RGBA

            Canvas(uint32_t w, uint32_t h) : width(w), height(h), pixels(size_t(w) * h * 4, 0.0f) {}

            void Blend(uint32_t x, uint32_t y, Color c, float coverage)
            {
                float a = c.a * coverage;
                float* p = &pixels[(size_t(y) * width + x) * 4];
                p[0] = c.r * a + p[0] * (1 - a);
                p[1] = c.g * a + p[1] * (1 - a);
                p[2] = c.b * a + p[2] * (1 - a);
                p[3] = a + p[3] * (1 - a);
            }

            // `distance(x, y)`: negative inside; `paint(x, y)`: the colour there.
            template <class Distance, class Paint>
            void Fill(Distance distance, Paint paint)
            {
                for (uint32_t y = 0; y < height; y++)
                    for (uint32_t x = 0; x < width; x++)
                    {
                        float px = x + 0.5f, py = y + 0.5f;
                        float coverage = std::clamp(0.5f - distance(px, py), 0.0f, 1.0f);
                        if (coverage > 0)
                            Blend(x, y, paint(px, py), coverage);
                    }
            }
            template <class Distance>
            void Fill(Distance distance, Color color)
            {
                Fill(distance, [&](float, float) { return color; });
            }

            void FillMask(const std::vector<float>& mask, Color color)
            {
                for (size_t i = 0; i < mask.size(); i++)
                    if (mask[i] > 0)
                        Blend(uint32_t(i % width), uint32_t(i / width), color, mask[i]);
            }
        };

        // Vertical gradient between y0 and y1.
        auto Gradient(Color top, Color bottom, float y0, float y1)
        {
            return [=](float, float y) { return Mix(top, bottom, (y - y0) / (y1 - y0)); };
        }

        auto Circle(float cx, float cy, float r)
        {
            return [=](float x, float y) { return std::hypot(x - cx, y - cy) - r; };
        }
        auto Ellipse(float cx, float cy, float rx, float ry)
        {
            return [=](float x, float y) { return (std::hypot((x - cx) / rx, (y - cy) / ry) - 1) * std::min(rx, ry); };
        }
        auto RoundBox(float cx, float cy, float hw, float hh, float radius)
        {
            return [=](float x, float y) {
                float qx = std::abs(x - cx) - (hw - radius), qy = std::abs(y - cy) - (hh - radius);
                return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - radius;
            };
        }
        float SegmentDistance(float x, float y, float ax, float ay, float bx, float by)
        {
            float dx = bx - ax, dy = by - ay;
            float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
            return std::hypot(x - ax - t * dx, y - ay - t * dy);
        }
        // A closed polyline stroked `thickness` wide (round joins).
        auto Outline(const std::vector<float>& points, float thickness)
        {
            return [=](float x, float y) {
                float best = 1e9f;
                size_t n = points.size() / 2;
                for (size_t i = 0; i < n; i++)
                {
                    size_t j = (i + 1) % n;
                    best = std::min(best,
                        SegmentDistance(x, y, points[i * 2], points[i * 2 + 1], points[j * 2], points[j * 2 + 1]));
                }
                return best - thickness / 2;
            };
        }
        // A filled triangle (x0, y0, x1, y1, x2, y2): the distance to its edges, negative inside.
        auto Polygon(const std::vector<float>& p)
        {
            return [=](float x, float y) {
                float edge = 1e9f;
                int sign = 0;
                bool inside = true;
                for (size_t i = 0; i < 3; i++)
                {
                    size_t j = (i + 1) % 3;
                    edge = std::min(edge, SegmentDistance(x, y, p[i * 2], p[i * 2 + 1], p[j * 2], p[j * 2 + 1]));
                    float cross =
                        (p[j * 2] - p[i * 2]) * (y - p[i * 2 + 1]) - (p[j * 2 + 1] - p[i * 2 + 1]) * (x - p[i * 2]);
                    int s = cross > 0 ? 1 : -1;
                    if (sign == 0)
                        sign = s;
                    else if (s != sign)
                        inside = false;
                }
                return inside ? -edge : edge;
            };
        }
        auto Stroke(float ax, float ay, float bx, float by, float thickness)
        {
            return [=](float x, float y) { return SegmentDistance(x, y, ax, ay, bx, by) - thickness / 2; };
        }
        template <class A, class B>
        auto Union(A a, B b)
        {
            return [=](float x, float y) { return std::min(a(x, y), b(x, y)); };
        }
        template <class A>
        auto Grow(A a, float by)
        {
            return [=](float x, float y) { return a(x, y) - by; };
        }

        // --- Text (Bungee, SIL OFL): a coverage mask with the ink centred on (cx, cy), fitted in maxWidth x maxHeight. ---

        std::vector<uint32_t> Codepoints(const std::string& text)
        {
            std::vector<uint32_t> out;
            for (size_t i = 0; i < text.size();)
            {
                uint8_t c = uint8_t(text[i]);
                int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
                uint32_t cp = extra == 0 ? c : c & (0x3F >> extra);
                for (int k = 1; k <= extra && i + k < text.size(); k++)
                    cp = cp << 6 | (uint8_t(text[i + k]) & 0x3F);
                out.push_back(cp < 128 ? uint32_t(toupper(int(cp))) : cp);
                i += extra + 1;
            }
            return out;
        }

        std::vector<float> TextMask(
            const Canvas& canvas, const std::string& text, float cx, float cy, float maxWidth, float maxHeight)
        {
            std::vector<float> mask(size_t(canvas.width) * canvas.height, 0.0f);
            std::vector<uint32_t> cps = Codepoints(text);
            if (!g_fontLoaded || cps.empty())
                return mask;

            // Ink box in font units.
            int pen = 0, x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
            std::vector<int> pens;
            for (size_t i = 0; i < cps.size(); i++)
            {
                int advance, bearing, bx0, by0, bx1, by1;
                stbtt_GetCodepointHMetrics(&g_font, int(cps[i]), &advance, &bearing);
                if (stbtt_GetCodepointBox(&g_font, int(cps[i]), &bx0, &by0, &bx1, &by1))
                {
                    x0 = std::min(x0, pen + bx0), x1 = std::max(x1, pen + bx1);
                    y0 = std::min(y0, by0), y1 = std::max(y1, by1);
                }
                pens.push_back(pen);
                pen += advance +
                       (i + 1 < cps.size() ? stbtt_GetCodepointKernAdvance(&g_font, int(cps[i]), int(cps[i + 1])) : 0);
            }
            if (x1 <= x0 || y1 <= y0)
                return mask;
            // At most the size a capital gets: a lone dash would fill the box.
            int hx0, hy0 = 0, hx1, hy1 = 0;
            stbtt_GetCodepointBox(&g_font, 'H', &hx0, &hy0, &hx1, &hy1);
            float scale = std::min(maxWidth / float(x1 - x0), maxHeight / float(std::max(y1 - y0, hy1 - hy0)));
            float originX = cx - scale * (x0 + x1) / 2, baseline = cy + scale * (y0 + y1) / 2;

            for (size_t i = 0; i < cps.size(); i++)
            {
                float x = originX + scale * pens[i];
                float shiftX = x - std::floor(x), shiftY = baseline - std::floor(baseline);
                int bx0, by0, bx1, by1;
                stbtt_GetCodepointBitmapBoxSubpixel(
                    &g_font, int(cps[i]), scale, scale, shiftX, shiftY, &bx0, &by0, &bx1, &by1);
                int w = bx1 - bx0, h = by1 - by0;
                if (w <= 0 || h <= 0)
                    continue;
                std::vector<uint8_t> bitmap(size_t(w) * h);
                stbtt_MakeCodepointBitmapSubpixel(
                    &g_font, bitmap.data(), w, h, w, scale, scale, shiftX, shiftY, int(cps[i]));
                int left = int(std::floor(x)) + bx0, top = int(std::floor(baseline)) + by0;
                for (int y = 0; y < h; y++)
                    for (int xx = 0; xx < w; xx++)
                    {
                        int px = left + xx, py = top + y;
                        if (px >= 0 && py >= 0 && px < int(canvas.width) && py < int(canvas.height))
                        {
                            float& m = mask[size_t(py) * canvas.width + px];
                            m = std::min(1.0f, m + bitmap[size_t(y) * w + xx] / 255.0f);
                        }
                    }
            }
            return mask;
        }

        // The mask grown by `radius` pixels (for outlines).
        std::vector<float> Dilate(const Canvas& canvas, const std::vector<float>& mask, float radius)
        {
            std::vector<float> out(mask.size(), 0.0f);
            int r = int(std::ceil(radius));
            for (int y = 0; y < int(canvas.height); y++)
                for (int x = 0; x < int(canvas.width); x++)
                {
                    float best = 0;
                    for (int dy = -r; dy <= r; dy++)
                        for (int dx = -r; dx <= r; dx++)
                        {
                            int sx = x + dx, sy = y + dy;
                            if (sx < 0 || sy < 0 || sx >= int(canvas.width) || sy >= int(canvas.height))
                                continue;
                            float weight = std::clamp(radius + 0.5f - std::hypot(float(dx), float(dy)), 0.0f, 1.0f);
                            best = std::max(best, mask[size_t(sy) * canvas.width + sx] * weight);
                        }
                    out[size_t(y) * canvas.width + x] = best;
                }
            return out;
        }

        void Text(Canvas& canvas, const std::string& text, float cx, float cy, float maxWidth, float maxHeight,
            Color color, Color outline, float outlineWidth)
        {
            std::vector<float> mask = TextMask(canvas, text, cx, cy, maxWidth, maxHeight);
            if (outlineWidth > 0)
                canvas.FillMask(Dilate(canvas, mask, outlineWidth), outline);
            canvas.FillMask(mask, color);
        }

        // --- The glyphs. Like the originals: round, a dark rim with a soft edge, a gloss on the upper half. -------------

        const Color Rim = Rgb(14, 14, 18);
        const Color Ink = Rgb(10, 10, 14, 0.85f);

        // A dark round button, `s` = its diameter, centred on (cx, cy).
        void RoundButton(Canvas& c, float cx, float cy, float s)
        {
            c.Fill(Circle(cx, cy, s * 0.5f), Rgb(0, 0, 0, 0.35f));            // soft edge, as the originals' shadow
            c.Fill(Circle(cx, cy, s * 0.475f), Rim);
            c.Fill(
                Circle(cx, cy, s * 0.43f), Gradient(Rgb(84, 86, 96), Rgb(28, 29, 34), cy - s * 0.43f, cy + s * 0.43f));
            c.Fill(Ellipse(cx, cy - s * 0.2f, s * 0.31f, s * 0.18f),
                Gradient(Rgb(255, 255, 255, 0.32f), Rgb(255, 255, 255, 0.03f), cy - s * 0.38f, cy - s * 0.02f));
        }

        // --- The Bold look: a glossy face in the button's colour, a thick ink outline, a soft highlight, a chunky mark. ---

        const Color BoldInk = Rgb(24, 22, 32);
        const Color Slate = Rgb(74, 92, 124); // the face of a button with no colour of its own (Start, the shoulders)
        const Color White = Rgb(255, 255, 255);

        bool Bold() { return g_look == Look::Bold; }

        // `outer`: the button's shape, `inner`: its face, filled from a lighter `base` at y0 to a darker one at y1.
        template <class Outer, class Inner>
        void BoldShape(Canvas& c, Outer outer, Inner inner, Color base, float y0, float y1)
        {
            c.Fill(Grow(outer, 1.0f), Rgb(0, 0, 0, 0.3f)); // a soft edge
            c.Fill(outer, BoldInk);
            c.Fill(inner, Gradient(Mix(base, White, 0.3f), Mix(base, Rgb(0, 0, 0), 0.22f), y0, y1));
        }
        void Highlight(Canvas& c, float cx, float cy, float rx, float ry)
        {
            c.Fill(
                Ellipse(cx, cy, rx, ry), Gradient(Rgb(255, 255, 255, 0.5f), Rgb(255, 255, 255, 0), cy - ry, cy + ry));
        }
        // A round button of diameter `s`.
        void BoldDisc(Canvas& c, float cx, float cy, float s, Color base)
        {
            float r = s * 0.48f, ink = s * 0.075f;
            BoldShape(c, Circle(cx, cy, r), Circle(cx, cy, r - ink), base, cy - r, cy + r);
            Highlight(c, cx, cy - r * 0.42f, r * 0.58f, r * 0.28f);
        }
        // A rounded box (hw, hh: half sizes).
        void BoldBox(Canvas& c, float cx, float cy, float hw, float hh, float radius, Color base)
        {
            float ink = std::min(hw, hh) * 0.16f;
            BoldShape(c, RoundBox(cx, cy, hw, hh, radius),
                RoundBox(cx, cy, hw - ink, hh - ink, std::max(radius - ink, 0.0f)), base, cy - hh, cy + hh);
            Highlight(c, cx, cy - hh * 0.4f, (hw - ink) * 0.8f, hh * 0.28f);
        }
        // A white mark with an ink edge (`s`: the button's size).
        template <class Shape>
        void BoldMark(Canvas& c, Shape shape, float s)
        {
            c.Fill(Grow(shape, s * 0.04f), BoldInk);
            c.Fill(shape, White);
        }
        void BoldText(Canvas& c, const std::string& text, float cx, float cy, float maxWidth, float maxHeight, float s)
        {
            Text(c, text, cx, cy, maxWidth, maxHeight, White, BoldInk, std::max(s * 0.045f, 1.0f));
        }

        // A face button's colour: Xbox by its letter (A green, B red, X blue, Y yellow), PlayStation by its shape's,
        // Nintendo by the letter at that place (A red, B yellow, X blue, Y green).
        Color FaceColour(Glyph glyph, Style style)
        {
            static const Color Xbox[] = { Rgb(88, 178, 52), Rgb(222, 62, 52), Rgb(50, 116, 222), Rgb(238, 182, 36) };
            static const Color PlayStation[] = { Rgb(58, 118, 216), Rgb(218, 60, 64), Rgb(204, 88, 178),
                Rgb(36, 166, 120) };
            static const Color Nintendo[] = { Rgb(238, 182, 36), Rgb(222, 62, 52), Rgb(66, 166, 70),
                Rgb(50, 116, 222) }; // south B, east A, west Y, north X
            size_t index = size_t(glyph);
            return style == Style::PlayStation || style == Style::PlayStation3 ? PlayStation[index]
                   : style == Style::Nintendo                                  ? Nintendo[index]
                                                                               : Xbox[index];
        }

        // A keycap filling a box (hw, hh: half sizes) with `label`.
        // A keycap's label: text, or the Mac's Return and Delete symbols, which the font does not have.
        void KeyText(
            Canvas& c, const std::string& label, float cx, float cy, float maxWidth, float maxHeight, Color ink)
        {
            const float k = std::min(maxWidth, maxHeight) * 0.5f, t = k * 0.3f;
            if (label == "↩")
                c.Fill(Union(Union(Stroke(cx + k, cy - k * 0.7f, cx + k, cy + k * 0.3f, t),
                                 Stroke(cx + k, cy + k * 0.3f, cx - k * 0.4f, cy + k * 0.3f, t)),
                           Polygon({ cx - k * 1.1f, cy + k * 0.3f, cx - k * 0.3f, cy - k * 0.4f, cx - k * 0.3f,
                               cy + k * 1.0f })),
                    ink);
            else if (label == "⌫")
                c.Fill(Union(Outline({ cx - k * 1.2f, cy, cx - k * 0.5f, cy - k * 0.75f, cx + k * 1.1f, cy - k * 0.75f,
                                         cx + k * 1.1f, cy + k * 0.75f, cx - k * 0.5f, cy + k * 0.75f },
                                 t * 0.8f),
                           Union(Stroke(cx, cy - k * 0.3f, cx + k * 0.6f, cy + k * 0.3f, t * 0.8f),
                               Stroke(cx, cy + k * 0.3f, cx + k * 0.6f, cy - k * 0.3f, t * 0.8f))),
                    ink);
            else
                Text(c, label, cx, cy, maxWidth, maxHeight, ink, {}, 0);
        }

        void Keycap(Canvas& c, float cx, float cy, float hw, float hh, const std::string& label, float textHeight)
        {
            float s = std::min(hw, hh);
            if (Bold()) // a cream cap, the key's name in ink
            {
                BoldBox(c, cx, cy, hw, hh, s * 0.3f, Rgb(246, 238, 218));
                float ink = s * 0.16f, faceW = hw - ink * 1.4f, faceH = hh - ink * 1.4f;
                KeyText(c, label, cx, cy, faceW * 1.7f, std::min(textHeight, faceH * 1.5f), BoldInk);
                return;
            }
            c.Fill(RoundBox(cx, cy, hw, hh, s * 0.3f), Rgb(0, 0, 0, 0.35f));
            c.Fill(RoundBox(cx, cy, hw - s * 0.05f, hh - s * 0.05f, s * 0.26f), Rim);
            c.Fill(RoundBox(cx, cy, hw - s * 0.13f, hh - s * 0.13f, s * 0.2f),
                Gradient(Rgb(196, 198, 206), Rgb(118, 120, 130), cy - hh, cy + hh));
            float top = cy - s * 0.07f, faceW = hw - s * 0.24f, faceH = hh - s * 0.3f;
            c.Fill(RoundBox(cx, top, faceW, faceH, s * 0.15f),
                Gradient(Rgb(252, 252, 254), Rgb(212, 214, 222), top - faceH, top + faceH));
            KeyText(c, label, cx, top, faceW * 1.7f, std::min(textHeight, faceH * 1.5f), Rgb(34, 35, 44));
        }

        void PlayStationSymbol(Canvas& c, Glyph glyph, float cx, float cy, float s)
        {
            float t = s * (Bold() ? 0.09f : 0.075f), k = s * 0.19f;
            auto draw = [&](auto shape, Color color) {
                if (Bold())
                    BoldMark(c, shape, s);
                else
                {
                    c.Fill(Grow(shape, s * 0.025f), Ink);
                    c.Fill(shape, color);
                }
            };
            switch (glyph)
            {
            case Glyph::A: // cross
                draw(Union(Stroke(cx - k, cy - k, cx + k, cy + k, t), Stroke(cx - k, cy + k, cx + k, cy - k, t)),
                    Rgb(132, 182, 240));
                break;
            case Glyph::B: // circle
                draw([=](float x, float y) { return std::abs(std::hypot(x - cx, y - cy) - k * 1.05f) - t / 2; },
                    Rgb(250, 108, 110));
                break;
            case Glyph::X: // square
                draw([=](float x,
                         float y) { return std::abs(RoundBox(cx, cy, k * 0.95f, k * 0.95f, s * 0.02f)(x, y)) - t / 2; },
                    Rgb(222, 150, 214));
                break;
            default: // triangle
                draw(Outline({ cx, cy - k * 1.15f, cx + k * 1.15f, cy + k * 0.8f, cx - k * 1.15f, cy + k * 0.8f }, t),
                    Rgb(72, 222, 170));
                break;
            }
        }

        // Xbox One / Series: a dark button with the letter in its colour (A green, B red, X blue, Y yellow).
        void XboxOneLetter(Canvas& c, Glyph glyph, float cx, float cy, float s)
        {
            static const char* const Letters[] = { "A", "B", "X", "Y" };
            static const Color Colors[] = { Rgb(110, 200, 80), Rgb(240, 80, 70), Rgb(70, 140, 245), Rgb(250, 200, 50) };
            int index = int(glyph);
            Text(c, Letters[index], cx, cy, s * 0.5f, s * 0.42f, Colors[index], Ink, s * 0.03f);
        }

        // Xbox A/B/X/Y by position: A bottom, B right, X left, Y top.
        void FaceButton(Canvas& c, Glyph glyph, Style style)
        {
            float s = float(std::min(c.width, c.height)), cx = c.width / 2.0f, cy = c.height / 2.0f;
            int index = int(glyph);
            if (style == Style::Keyboard && !g_keys[index].empty())
            {
                Keycap(c, cx, cy, s * 0.48f, s * 0.48f, g_keys[index], s * 0.36f);
                return;
            }
            if (style == Style::Keyboard) // an action with no key: the pad's button
                style = Style::Xbox360;
            static const char* const NintendoLetters[] = { "B", "A", "Y", "X" }; // south B, east A, west Y, north X
            if (Bold())
            {
                static const char* const XboxLetters[] = { "A", "B", "X", "Y" };
                BoldDisc(c, cx, cy, s * 0.96f, FaceColour(glyph, style));
                if (IsPlayStation(style))
                    PlayStationSymbol(c, glyph, cx, cy, s);
                else
                    BoldText(c, (style == Style::Nintendo ? NintendoLetters : XboxLetters)[index], cx, cy, s * 0.5f,
                        s * 0.44f, s);
                return;
            }
            RoundButton(c, cx, cy, s * 0.96f);
            if (IsPlayStation(style))
                PlayStationSymbol(c, glyph, cx, cy, s);
            else if (style == Style::XboxOne)
                XboxOneLetter(c, glyph, cx, cy, s);
            else
                Text(c, NintendoLetters[index], cx, cy, s * 0.5f, s * 0.4f, Rgb(244, 244, 246), Ink, s * 0.03f);
        }

        // A dark pill (Start or Back on PlayStation) with a label.
        void Pill(Canvas& c, float cx, float cy, float hw, float hh, const char* label, float radius = -1)
        {
            float r = radius < 0 ? hh : radius;
            if (Bold())
            {
                BoldBox(c, cx, cy, hw, hh, r, Slate);
                BoldText(c, label, cx, cy, hw * 1.45f, hh * 0.6f, std::min(hw, hh) * 2);
                return;
            }
            c.Fill(RoundBox(cx, cy, hw + 2, hh + 2, r + 2), Rgb(0, 0, 0, 0.35f));
            c.Fill(RoundBox(cx, cy, hw, hh, r), Rim);
            c.Fill(RoundBox(cx, cy, hw - hh * 0.12f, hh * 0.88f, r * 0.88f),
                Gradient(Rgb(84, 86, 96), Rgb(28, 29, 34), cy - hh, cy + hh));
            c.Fill(Ellipse(cx, cy - hh * 0.42f, hw * 0.75f, hh * 0.36f),
                Gradient(Rgb(255, 255, 255, 0.3f), Rgb(255, 255, 255, 0.03f), cy - hh * 0.8f, cy - hh * 0.05f));
            Text(c, label, cx, cy, hw * 1.55f, hh * 0.55f, Rgb(244, 244, 246), Ink, 1.5f);
        }

        // A shoulder button (a bumper, wide, or a trigger, tall) filling the canvas: a dark box with the style's label, or a keycap.
        void Shoulder(Canvas& c, Glyph glyph, Style style)
        {
            int index = int(glyph) - int(Glyph::LeftBumper); // LB, RB, LT, RT
            float cx = c.width * 0.5f, cy = c.height * 0.5f, hw = c.width * 0.5f - 1, hh = c.height * 0.5f - 1;
            if (style == Style::Keyboard && !g_keys[6 + index].empty())
            {
                Keycap(c, cx, cy, hw, hh, g_keys[6 + index], std::min(hw, hh) * 1.1f);
                return;
            }
            if (style == Style::Keyboard)
                style = Style::Xbox360;
            static const char* const Labels[4][4] = { { "LB", "RB", "LT", "RT" }, { "L1", "R1", "L2", "R2" },
                { "L", "R", "ZL", "ZR" }, { "LB", "RB", "LT", "RT" } };
            size_t row = IsPlayStation(style) ? 1 : style == Style::Nintendo ? 2 : 0;
            Pill(c, cx, cy, hw, hh, Labels[row][index], index < 2 ? hh : std::min(hw, hh) * 0.45f);
        }

        // A white symbol with a dark edge, on a round button of diameter `s`.
        template <class Shape>
        void SymbolButton(Canvas& c, float cx, float cy, float s, Shape shape)
        {
            RoundButton(c, cx, cy, s);
            c.Fill(Grow(shape, s * 0.025f), Ink);
            c.Fill(shape, Rgb(244, 244, 246));
        }

        // START (or BACK) in the box (hw, hh: half sizes) centred in the canvas. SSA's START texture is a white pill
        // (x 2-125, y 23-105 of 128x128) with a play arrow; Giants' atlas cells are pills too, ▷ for START and ◁ for BACK.
        void MenuButton(Canvas& c, Style style, bool start, float hw, float hh)
        {
            float cx = c.width * 0.5f, cy = c.height * 0.5f, s = std::min(hh * 2, hw * 2);
            if (style == Style::Keyboard && g_keys[start ? 4 : 5].empty())
                style = Style::Xbox360;
            if (Bold() && style != Style::Keyboard && style != Style::PlayStation3 &&
                (style != Style::PlayStation || !start))
            {
                // A slate pill with a white mark: the 360's arrows, Menu and View, the touchpad, plus and minus.
                BoldBox(c, cx, cy, hw, hh, hh, Slate);
                float k = s * 0.2f, t = s * 0.09f, d = start ? 1.0f : -1.0f;
                switch (style)
                {
                case Style::Xbox360:
                    BoldMark(
                        c, Polygon({ cx - d * k * 0.8f, cy - k, cx + d * k * 1.1f, cy, cx - d * k * 0.8f, cy + k }), s);
                    break;
                case Style::XboxOne:
                    if (start)
                        BoldMark(c,
                            Union(Stroke(cx - k, cy - k * 0.7f, cx + k, cy - k * 0.7f, t),
                                Union(Stroke(cx - k, cy, cx + k, cy, t),
                                    Stroke(cx - k, cy + k * 0.7f, cx + k, cy + k * 0.7f, t))),
                            s);
                    else
                        BoldMark(c,
                            Union(
                                [=](float x, float y) {
                                    return std::abs(RoundBox(
                                               cx - k * 0.35f, cy - k * 0.35f, k * 0.65f, k * 0.5f, s * 0.02f)(x, y)) -
                                           t / 3;
                                },
                                RoundBox(cx + k * 0.35f, cy + k * 0.35f, k * 0.65f, k * 0.5f, s * 0.02f)),
                            s);
                    break;
                case Style::PlayStation: // the touchpad
                    BoldMark(
                        c,
                        [=](float x, float y) {
                            return std::abs(RoundBox(cx, cy, std::min(hw * 0.55f, k * 2), k * 0.75f, k * 0.25f)(x, y)) -
                                   t / 3;
                        },
                        s);
                    break;
                default: // Nintendo
                    if (start)
                        BoldMark(c,
                            Union(Stroke(cx - k, cy, cx + k, cy, t * 1.3f), Stroke(cx, cy - k, cx, cy + k, t * 1.3f)),
                            s);
                    else
                        BoldMark(c, Stroke(cx - k, cy, cx + k, cy, t * 1.3f), s);
                    break;
                }
                return;
            }
            switch (style)
            {
            case Style::Keyboard: Keycap(c, cx, cy, hw, hh, g_keys[start ? 4 : 5], hh * 0.7f); break;
            case Style::PlayStation3: Pill(c, cx, cy, hw, hh, start ? "START" : "SELECT"); break;
            case Style::PlayStation:
                if (start)
                    Pill(c, cx, cy, hw, hh, "OPTIONS");
                else // the touchpad (BACK is the touchpad's click, or Share / Create): a wide dark pad with a soft gloss
                {
                    float pw = std::min(hw, hh * 1.9f), ph = std::min(hh, pw * 0.55f), r = ph * 0.35f;
                    c.Fill(RoundBox(cx, cy, pw + 2, ph + 2, r + 2), Rgb(0, 0, 0, 0.35f));
                    c.Fill(RoundBox(cx, cy, pw, ph, r), Rim);
                    c.Fill(RoundBox(cx, cy, pw - ph * 0.14f, ph * 0.86f, r * 0.86f),
                        Gradient(Rgb(84, 86, 96), Rgb(28, 29, 34), cy - ph, cy + ph));
                    c.Fill(Ellipse(cx, cy - ph * 0.4f, pw * 0.8f, ph * 0.3f),
                        Gradient(
                            Rgb(255, 255, 255, 0.28f), Rgb(255, 255, 255, 0.03f), cy - ph * 0.75f, cy - ph * 0.1f));
                }
                break;
            case Style::
                Xbox360: // a silver round button with a play arrow (START) or a back arrow (BACK), as on the pad
            {
                float k = s * 0.17f;
                c.Fill(Circle(cx, cy, s * 0.5f), Rgb(0, 0, 0, 0.35f));
                c.Fill(Circle(cx, cy, s * 0.475f), Rgb(70, 72, 78));
                c.Fill(Circle(cx, cy, s * 0.43f),
                    Gradient(Rgb(236, 238, 242), Rgb(160, 164, 172), cy - s * 0.43f, cy + s * 0.43f));
                float d = start ? 1.0f : -1.0f;
                c.Fill(Polygon({ cx - d * k * 0.8f, cy - k, cx + d * k * 1.1f, cy, cx - d * k * 0.8f, cy + k }),
                    Rgb(30, 31, 36));
                break;
            }
            case Style::XboxOne:
            {
                float k = s * 0.2f, t = s * 0.075f, gap = s * 0.14f;
                if (start) // Menu: three lines
                    SymbolButton(c, cx, cy, s,
                        Union(Stroke(cx - k, cy - gap, cx + k, cy - gap, t),
                            Union(Stroke(cx - k, cy, cx + k, cy, t), Stroke(cx - k, cy + gap, cx + k, cy + gap, t))));
                else // View: two overlapping windows
                {
                    float w = s * 0.13f, o = s * 0.07f;
                    SymbolButton(c, cx, cy, s,
                        Union(
                            [=](float x, float y) {
                                return std::abs(RoundBox(cx - o, cy - o, w, w * 0.8f, s * 0.02f)(x, y)) - t / 2;
                            },
                            RoundBox(cx + o, cy + o, w, w * 0.8f, s * 0.02f)));
                }
                break;
            }
            default: // Nintendo: plus and minus
            {
                float k = s * 0.24f, t = s * 0.13f;
                if (start)
                    SymbolButton(
                        c, cx, cy, s, Union(Stroke(cx - k, cy, cx + k, cy, t), Stroke(cx, cy - k, cx, cy + k, t)));
                else
                    SymbolButton(c, cx, cy, s, Stroke(cx - k, cy, cx + k, cy, t));
                break;
            }
            }
        }

        // The four keys of a stick (up, down, left, right in the bindings) as one label: "WASD" when each is one character.
        std::string StickKeys(size_t first, const char* otherwise)
        {
            const std::string &up = g_keys[first], &down = g_keys[first + 1], &left = g_keys[first + 2],
                              &right = g_keys[first + 3];
            if (up.size() == 1 && down.size() == 1 && left.size() == 1 && right.size() == 1)
                return up + left + down + right;
            return otherwise;
        }

        // A small stick picture of a font atlas (Giants: a dark stick top with "LS" / "RS"): a round button with the label.
        void StickIcon(Canvas& c, Style style, bool left)
        {
            float s = float(std::min(c.width, c.height)), cx = c.width / 2.0f, cy = c.height / 2.0f;
            if (style == Style::Keyboard)
            {
                Keycap(
                    c, cx, cy, c.width * 0.48f, s * 0.36f, StickKeys(left ? 10 : 14, left ? "MOVE" : "CAM"), s * 0.3f);
                return;
            }
            const char* label = IsPlayStation(style) ? (left ? "L3" : "R3") : (left ? "LS" : "RS");
            if (Bold())
            {
                BoldDisc(c, cx, cy, s * 0.96f, Slate);
                BoldText(c, label, cx, cy, s * 0.58f, s * 0.36f, s);
                return;
            }
            RoundButton(c, cx, cy, s * 0.96f);
            Text(c, label, cx, cy, s * 0.6f, s * 0.36f, Rgb(244, 244, 246), Ink, s * 0.03f);
        }

        // The right stick on a 3D prompt: 256x256, opaque, the stick's top seen from above centred near (106, 104).
        void RightStick(Canvas& c, Style style)
        {
            float k = c.width / 256.0f, cx = 106 * k, cy = 104 * k, r = 94 * k;
            c.Fill([](float, float) { return -1.0f; }, Rgb(44, 44, 46));
            if (Bold())
                BoldDisc(c, cx, cy, r * 2 / 0.96f, style == Style::Keyboard ? Rgb(96, 98, 108) : Slate);
            else
            {
                c.Fill(Circle(cx, cy, r), Rgb(24, 24, 26));
                c.Fill(Circle(cx, cy, r * 0.94f), Gradient(Rgb(96, 97, 100), Rgb(50, 50, 54), cy - r, cy + r));
                c.Fill([=](float x, float y) { return std::abs(std::hypot(x - cx, y - cy) - r * 0.8f) - r * 0.03f; },
                    Rgb(0, 0, 0, 0.25f));
            }
            if (style == Style::Keyboard)
            {
                // The camera keys as an inverted T: up above left, down, right.
                float key = r * 0.42f, gap = r * 0.04f;
                float row = cy + key * 0.5f + gap / 2;
                auto cap = [&](float x, float y, const std::string& label) {
                    if (!label.empty())
                        Keycap(c, x, y, key / 2, key / 2, label, key * 0.4f);
                };
                cap(cx, row - key - gap, g_keys[14]);
                cap(cx - key - gap, row, g_keys[16]);
                cap(cx, row, g_keys[15]);
                cap(cx + key + gap, row, g_keys[17]);
                return;
            }
            const char* label = IsPlayStation(style) ? "R3" : "RS";
            if (Bold())
                BoldText(c, label, cx, cy, r * 1.0f, r * 0.6f, r * 2);
            else
                Text(c, label, cx, cy, r * 1.1f, r * 0.62f, Rgb(250, 248, 250), {}, 0);
        }

        // RGBA8 levels (straight alpha) of `glyph` drawn for `style`.
        // A small key of an arrow cluster: its bound key when that is one character, else an arrow (dx, dy) on the cap.
        void ArrowKey(Canvas& c, float cx, float cy, float h, const std::string& key, float dx, float dy)
        {
            if (key.empty())
                return;
            if (key.size() == 1)
            {
                Keycap(c, cx, cy, h, h, key, h * 0.8f);
                return;
            }
            Keycap(c, cx, cy, h, h, "", h);
            float k = h * 0.32f, top = Bold() ? cy : cy - h * 0.07f, px = -dy,
                  py = dx; // the arrow's tip along (dx, dy)
            c.Fill(Polygon({ cx + dx * k, top + dy * k, cx - dx * k + px * k, top - dy * k + py * k,
                       cx - dx * k - px * k, top - dy * k - py * k }),
                Rgb(34, 35, 44));
        }

        // Four keys as an inverted T (up above left, down, right), centred on (cx, cy); `first`: the up key's binding.
        void ArrowCluster(Canvas& c, float cx, float cy, float key, size_t first)
        {
            float h = key / 2, gap = key * 0.08f, row = cy + h + gap / 2;
            ArrowKey(c, cx, row - key - gap, h, g_keys[first], 0, -1);
            ArrowKey(c, cx - key - gap, row, h, g_keys[first + 2], -1, 0);
            ArrowKey(c, cx, row, h, g_keys[first + 1], 0, 1);
            ArrowKey(c, cx + key + gap, row, h, g_keys[first + 3], 1, 0);
        }

        void Paint(Canvas& canvas, Glyph glyph, Style style, bool cell);

        // `glyph` drawn for `style` in the box (hw, hh: half sizes) centred on (cx, cy), over what the canvas holds.
        void Stamp(Canvas& c, Glyph glyph, Style style, float cx, float cy, float hw, float hh)
        {
            Canvas picture(uint32_t(std::lround(hw * 2)), uint32_t(std::lround(hh * 2)));
            Paint(picture, glyph, style, true);
            int left = int(std::lround(cx - hw)), top = int(std::lround(cy - hh));
            for (uint32_t y = 0; y < picture.height; y++)
                for (uint32_t x = 0; x < picture.width; x++)
                {
                    int tx = left + int(x), ty = top + int(y);
                    if (tx < 0 || ty < 0 || tx >= int(c.width) || ty >= int(c.height))
                        continue;
                    const float* from = &picture.pixels[(size_t(y) * picture.width + x) * 4];
                    float* to = &c.pixels[(size_t(ty) * c.width + size_t(tx)) * 4];
                    for (int i = 0; i < 4; i++)
                        to[i] = from[i] + to[i] * (1 - from[3]);
                }
        }

        // SSA's Controls page pad (360_controller, 256x256): a plain pad shape with, where each button is, a keycap of the
        // bound key or (Bold look, a pad) the style's button, so that the page's leader lines (another texture) point at
        // them. The places are the original's (centres measured on the disc's texture, in 256ths).
        void ControllerKeys(Canvas& c, Style style)
        {
            float k = c.width / 256.0f;
            auto at = [&](float v) { return v * k; };
            auto body = Union(RoundBox(at(128), at(112), at(108), at(56), at(44)),
                Union(Circle(at(66), at(160), at(44)), Circle(at(190), at(160), at(44))));
            if (Bold())
            {
                c.Fill(Grow(body, at(4)), BoldInk);
                c.Fill(body, Gradient(Rgb(214, 218, 228), Rgb(150, 156, 172), at(56), at(204)));
            }
            else
                c.Fill(body, Rgb(70, 72, 80, 0.92f));
            if (style != Style::Keyboard)
            {
                auto stamp = [&](Glyph glyph, float x, float y, float hw, float hh) {
                    Stamp(c, glyph, style, at(x), at(y), at(hw), at(hh));
                };
                stamp(Glyph::LeftBumper, 62.5f, 57, 17, 9);
                stamp(Glyph::RightBumper, 193.5f, 57, 17, 9);
                stamp(Glyph::LeftStickIcon, 62.5f, 91.5f, 15, 15);
                stamp(Glyph::RightStickIcon, 159.5f, 131.5f, 15, 15);
                stamp(Glyph::Back, 105.5f, 94, 12, 8);
                stamp(Glyph::Start, 151, 94, 12, 8);
                stamp(Glyph::A, 192.5f, 108.5f, 10, 10);
                stamp(Glyph::B, 209.5f, 91.5f, 10, 10);
                stamp(Glyph::X, 175, 92, 10, 10);
                stamp(Glyph::Y, 192.5f, 75.5f, 10, 10);
                // the d-pad: a plus in ink
                float t = at(9), arm = at(13);
                BoldShape(c,
                    Union(RoundBox(at(94), at(130.5f), arm, t, at(2)), RoundBox(at(94), at(130.5f), t, arm, at(2))),
                    Union(RoundBox(at(94), at(130.5f), arm - at(2.5f), t - at(2.5f), at(1)),
                        RoundBox(at(94), at(130.5f), t - at(2.5f), arm - at(2.5f), at(1))),
                    Slate, at(130.5f) - arm, at(130.5f) + arm);
                return;
            }
            auto cap = [&](float x, float y, float hw, float hh, const std::string& label) {
                if (!label.empty())
                    Keycap(c, at(x), at(y), at(hw), at(hh), label, at(hh) * 1.1f);
            };
            cap(62.5f, 57, 15, 8, g_keys[6]); // LB
            cap(193.5f, 57, 15, 8, g_keys[7]); // RB
            cap(62.5f, 91.5f, 24, 13, StickKeys(10, "MOVE"));
            cap(159.5f, 131.5f, 24, 13, StickKeys(14, "CAM"));
            cap(105.5f, 94, 11, 9, g_keys[5]); // Back
            cap(151, 94, 11, 9, g_keys[4]); // Start
            cap(192.5f, 108.5f, 10, 10, g_keys[0]); // A
            cap(209.5f, 91.5f, 10, 10, g_keys[1]); // B
            cap(175, 92, 10, 10, g_keys[2]); // X
            cap(192.5f, 75.5f, 10, 10, g_keys[3]); // Y
            ArrowCluster(c, at(94), at(130.5f), at(13), 18); // the d-pad
        }

        // SSA's blue arrows (arrow_rl 64x32, arrow_ud 32x32) on the keyboard: the left stick's keys, side by side or stacked.
        void ArrowKeys(Canvas& c, bool leftRight)
        {
            float w = float(c.width), h = float(c.height);
            if (leftRight)
            {
                float half = std::min(w / 4, h / 2) - 1;
                ArrowKey(c, w * 0.25f, h / 2, half, g_keys[12], -1, 0);
                ArrowKey(c, w * 0.75f, h / 2, half, g_keys[13], 1, 0);
            }
            else
            {
                float half = std::min(w / 2, h / 4) - 1;
                ArrowKey(c, w / 2, h * 0.25f, half, g_keys[10], 0, -1);
                ArrowKey(c, w / 2, h * 0.75f, half, g_keys[11], 0, 1);
            }
        }

        // Paints `glyph` for `style` into the canvas: a whole texture (SSA's layouts) or an atlas cell (its bounding box).
        void Paint(Canvas& canvas, Glyph glyph, Style style, bool cell)
        {
            if (glyph == Glyph::Start || glyph == Glyph::Back)
            {
                if (cell)
                    MenuButton(canvas, style, glyph == Glyph::Start, canvas.width * 0.5f - 1, canvas.height * 0.5f - 1);
                else
                    MenuButton(canvas, style, glyph == Glyph::Start, canvas.width * 0.48f, canvas.height * 0.32f);
            }
            else if (glyph == Glyph::Controller)
                ControllerKeys(canvas, style);
            else if (glyph == Glyph::ArrowsLeftRight || glyph == Glyph::ArrowsUpDown)
                ArrowKeys(canvas, glyph == Glyph::ArrowsLeftRight);
            else if (glyph == Glyph::RightStick)
                RightStick(canvas, style);
            else if (glyph == Glyph::LeftStickIcon || glyph == Glyph::RightStickIcon)
                StickIcon(canvas, style, glyph == Glyph::LeftStickIcon);
            else if (glyph >= Glyph::LeftBumper && glyph <= Glyph::RightTrigger)
                Shoulder(canvas, glyph, style);
            else
                FaceButton(canvas, glyph, style);
        }

        // RGBA8 levels (straight alpha) of the canvas, each a box filter of the one above.
        std::vector<std::vector<uint32_t>> Levels(Canvas canvas, uint32_t levels)
        {
            std::vector<std::vector<uint32_t>> out;
            for (uint32_t level = 0; level < levels; level++)
            {
                if (level > 0)
                {
                    // Box filter of the premultiplied level above.
                    Canvas smaller(std::max(canvas.width / 2, 1u), std::max(canvas.height / 2, 1u));
                    for (uint32_t y = 0; y < smaller.height; y++)
                        for (uint32_t x = 0; x < smaller.width; x++)
                            for (int i = 0; i < 4; i++)
                            {
                                float sum = 0;
                                for (uint32_t dy = 0; dy < 2; dy++)
                                    for (uint32_t dx = 0; dx < 2; dx++)
                                    {
                                        uint32_t sx = std::min(x * 2 + dx, canvas.width - 1),
                                                 sy = std::min(y * 2 + dy, canvas.height - 1);
                                        sum += canvas.pixels[(size_t(sy) * canvas.width + sx) * 4 + i];
                                    }
                                smaller.pixels[(size_t(y) * smaller.width + x) * 4 + i] = sum / 4;
                            }
                    canvas = std::move(smaller);
                }
                std::vector<uint32_t> rgba(size_t(canvas.width) * canvas.height);
                for (size_t i = 0; i < rgba.size(); i++)
                {
                    const float* p = &canvas.pixels[i * 4];
                    float a = p[3];
                    auto channel = [&](float v) {
                        return uint32_t(std::lround(std::clamp(a > 0 ? v / a : 0.0f, 0.0f, 1.0f) * 255));
                    };
                    rgba[i] = channel(p[0]) | channel(p[1]) << 8 | channel(p[2]) << 16 |
                              uint32_t(std::lround(std::clamp(a, 0.0f, 1.0f) * 255)) << 24;
                }
                out.push_back(std::move(rgba));
            }
            return out;
        }

    }

    bool LoadFont()
    {
        g_fontLoaded = stbtt_InitFont(&g_font, g_embeddedBungee, stbtt_GetFontOffsetForIndex(g_embeddedBungee, 0)) != 0;
        return g_fontLoaded;
    }

    bool FontLoaded() { return g_fontLoaded; }

    std::vector<float> TextCoverage(
        uint32_t width, uint32_t height, const std::string& text, float cx, float cy, float maxWidth, float maxHeight)
    {
        return TextMask(Canvas(width, height), text, cx, cy, maxWidth, maxHeight);
    }

    void SetKey(size_t index, std::string label)
    {
        if (index < KeyCount)
            g_keys[index] = std::move(label);
    }

    const std::string& Key(size_t index) { return g_keys[index < KeyCount ? index : 0]; }

    void SetLook(Look look) { g_look = look; }

    Look CurrentLook() { return g_look; }

    bool Drawn(Glyph glyph, Style style)
    {
        if (glyph == Glyph::ArrowsLeftRight || glyph == Glyph::ArrowsUpDown)
            return style == Style::Keyboard;
        if (glyph == Glyph::Controller && g_look == Look::Classic)
            return style == Style::Keyboard;
        return style != Style::Xbox360 || g_look == Look::Bold;
    }

    std::vector<uint32_t> Picture(Glyph glyph, Style style, uint32_t width, uint32_t height, bool cell)
    {
        Canvas canvas(width, height);
        Paint(canvas, glyph, style, cell);
        return Levels(std::move(canvas), 1)[0];
    }

    std::optional<Box> Ink(const std::vector<uint32_t>& base, uint32_t width, uint32_t height)
    {
        if (base.size() != size_t(width) * height)
            return std::nullopt;
        Box box{ width, height, 0, 0 };
        for (uint32_t y = 0; y < height; y++)
            for (uint32_t x = 0; x < width; x++)
                if ((base[size_t(y) * width + x] >> 24) >= 128)
                    box = { std::min(box.x0, x), std::min(box.y0, y), std::max(box.x1, x), std::max(box.y1, y) };
        if (box.x0 > box.x1 || box.y0 > box.y1)
            return std::nullopt;
        return box;
    }

    // RGBA8 levels of a whole-texture glyph; `plate`: centred, at 4/5 of the size, on an opaque dark plate (a world
    // prompt's face shows the picture through its own outline, a disc or a pill).
    std::vector<std::vector<uint32_t>> Draw(Glyph glyph, Style style, uint32_t width, uint32_t height, uint32_t levels,
        bool flipped, bool plate, const std::optional<Box>& inside)
    {
        Canvas canvas(width, height);
        if (inside && !plate && inside->x1 < width && inside->y1 < height)
        {
            // In display rows: the canvas is turned to the stored rows below.
            float hw = (inside->x1 - inside->x0 + 1) / 2.0f, hh = (inside->y1 - inside->y0 + 1) / 2.0f;
            float top = float(flipped ? height - 1 - inside->y1 : inside->y0);
            Stamp(canvas, glyph, style, inside->x0 + hw, top + hh, hw, hh);
        }
        else if (plate)
        {
            canvas.Fill([](float, float) { return -1.0f; }, Rgb(34, 36, 42));
            Canvas picture(width * 4 / 5, height * 4 / 5);
            Paint(picture, glyph, style, false);
            uint32_t left = (width - picture.width) / 2, top = (height - picture.height) / 2;
            for (uint32_t y = 0; y < picture.height; y++)
                for (uint32_t x = 0; x < picture.width; x++)
                {
                    const float* from = &picture.pixels[(size_t(y) * picture.width + x) * 4];
                    float* to = &canvas.pixels[(size_t(top + y) * width + left + x) * 4];
                    for (int c = 0; c < 4; c++)
                        to[c] = from[c] + to[c] * (1 - from[3]);
                }
        }
        else
            Paint(canvas, glyph, style, false);
        if (flipped)
            for (uint32_t y = 0; y < height / 2; y++)
                std::swap_ranges(&canvas.pixels[size_t(y) * width * 4], &canvas.pixels[size_t(y + 1) * width * 4],
                    &canvas.pixels[size_t(height - 1 - y) * width * 4]);
        return Levels(std::move(canvas), levels);
    }

    // RGBA8 levels of an atlas: the guest's base level with each cell (and a pixel around it, the original's soft edge)
    // cleared and redrawn (`over`, a model's texture: drawn over the game's pixels instead), upside down when the
    // texture is.
    std::vector<std::vector<uint32_t>> DrawAtlas(const Texture& atlas, Style style, const std::vector<uint32_t>& base,
        uint32_t width, uint32_t height, uint32_t levels)
    {
        Canvas canvas(width, height);
        for (size_t i = 0; i < base.size(); i++)
        {
            float a = float(base[i] >> 24) / 255.0f;
            for (int c = 0; c < 3; c++)
                canvas.pixels[i * 4 + c] = float((base[i] >> (c * 8)) & 0xFF) / 255.0f * a;
            canvas.pixels[i * 4 + 3] = a;
        }
        for (const Cell& cell : atlas.cells)
        {
            if (cell.x1 >= width || cell.y1 >= height)
                continue;
            if (!atlas.over)
                for (uint32_t y = cell.y0 > 0 ? cell.y0 - 1u : 0u; y <= std::min<uint32_t>(cell.y1 + 1u, height - 1);
                    y++)
                    for (uint32_t x = cell.x0 > 0 ? cell.x0 - 1u : 0u; x <= std::min<uint32_t>(cell.x1 + 1u, width - 1);
                        x++)
                        std::fill_n(&canvas.pixels[(size_t(y) * width + x) * 4], 4, 0.0f);
            Canvas glyph(cell.x1 - cell.x0 + 1u, cell.y1 - cell.y0 + 1u);
            if (cell.turned)
            {
                Canvas upright(glyph.height, glyph.width);
                Paint(upright, cell.glyph, style, true);
                for (uint32_t y = 0; y < upright.height; y++)
                    for (uint32_t x = 0; x < upright.width; x++)
                        std::copy_n(&upright.pixels[(size_t(y) * upright.width + x) * 4], 4,
                            &glyph.pixels[(size_t(x) * glyph.width + glyph.width - 1 - y) * 4]);
            }
            else
                Paint(glyph, cell.glyph, style, true);
            for (uint32_t y = 0; y < glyph.height; y++)
            {
                uint32_t row = cell.y0 + (atlas.flipped ? glyph.height - 1 - y : y);
                for (uint32_t x = 0; x < glyph.width; x++)
                {
                    const float* from = &glyph.pixels[(size_t(y) * glyph.width + x) * 4];
                    float* to = &canvas.pixels[(size_t(row) * width + cell.x0 + x) * 4];
                    for (int c = 0; c < 4; c++) // premultiplied "over" (the cleared cell: a copy)
                        to[c] = from[c] + to[c] * (1 - from[3]);
                }
            }
        }
        std::vector<std::vector<uint32_t>> out = Levels(std::move(canvas), levels);
        // Outside the cells every level stays the game's, its colour under alpha 0 too: Trap Team's hints take their
        // white from this atlas, and the canvas is premultiplied.
        std::vector<uint32_t> plain = base;
        for (uint32_t level = 0; level < levels; level++)
        {
            uint32_t w = std::max(width >> level, 1u), h = std::max(height >> level, 1u);
            if (level > 0)
            {
                uint32_t aboveWidth = std::max(width >> (level - 1), 1u),
                         aboveHeight = std::max(height >> (level - 1), 1u);
                std::vector<uint32_t> smaller(size_t(w) * h);
                for (uint32_t y = 0; y < h; y++)
                    for (uint32_t x = 0; x < w; x++)
                    {
                        uint32_t sum[4] = {};
                        for (uint32_t dy = 0; dy < 2; dy++)
                            for (uint32_t dx = 0; dx < 2; dx++)
                            {
                                uint32_t texel = plain[size_t(std::min(y * 2 + dy, aboveHeight - 1)) * aboveWidth +
                                                       std::min(x * 2 + dx, aboveWidth - 1)];
                                for (int c = 0; c < 4; c++)
                                    sum[c] += (texel >> (c * 8)) & 0xFF;
                            }
                        for (int c = 0; c < 4; c++)
                            smaller[size_t(y) * w + x] |= (sum[c] / 4) << (c * 8);
                    }
                plain = std::move(smaller);
            }
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++)
                {
                    bool touched = false;
                    for (const Cell& cell : atlas.cells)
                        touched = touched || (((x + 1) << level) > cell.x0 && (x << level) <= cell.x1 + 1u &&
                                                 ((y + 1) << level) > cell.y0 && (y << level) <= cell.y1 + 1u);
                    if (!touched)
                        out[level][size_t(y) * w + x] = plain[size_t(y) * w + x];
                }
        }
        return out;
    }

}

namespace glyphs
{
    std::string KeycapLabel(const char* plain, const char* shifted, const std::string& settingName)
    {
        std::string label = plain != nullptr && *plain != '\0' ? plain : settingName;
        // A number-row key types a symbol unshifted on some layouts (French: the 3 key gives '"', which Bungee draws as
        // two bars); its keycap is printed with the digit, which Shift types.
        if (shifted != nullptr && shifted[0] >= '0' && shifted[0] <= '9' && shifted[1] == '\0' &&
            !(label.size() == 1 && label[0] >= '0' && label[0] <= '9'))
            return shifted;
        static const std::pair<const char*, const char*> Short[] = {
#ifdef __APPLE__ // "return" and "delete" there, too long for a cell: drawn as symbols (Keycap)
            { "Return", "↩" },
            { "Backspace", "⌫" },
#else
            { "Return", "Enter" },
            { "Backspace", "Bksp" },
#endif
            { "Left Alt", "Alt" },
            { "Right Alt", "Alt" },
            { "Escape", "Esc" },
            { "Left Shift", "Shift" },
            { "Right Shift", "Shift" },
            { "Left Ctrl", "Ctrl" },
            { "Right Ctrl", "Ctrl" },
            { "Left GUI", "Cmd" },
            { "Right GUI", "Cmd" },
            { "CapsLock", "Caps" },
        };
        for (const auto& [from, to] : Short)
            if (label == from)
                return to;
        if (label.starts_with("Keypad "))
            return "Num" + label.substr(7);
        return label;
    }
}
