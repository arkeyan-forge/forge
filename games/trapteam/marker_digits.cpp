#include "marker_digits.h"
#include <algorithm>

namespace
{
    bool White(uint32_t pixel)
    {
        const uint32_t r = pixel & 0xFF, g = (pixel >> 8) & 0xFF, b = (pixel >> 16) & 0xFF, a = pixel >> 24;
        return a > 200 && r > 200 && g > 200 && b > 200;
    }
}

std::optional<std::pair<trapteam::markers::Box, trapteam::markers::Box>> trapteam::markers::Numbers(
    const std::vector<uint32_t>& rgba, uint32_t width, uint32_t height)
{
    if (rgba.size() != size_t(width) * height || width == 0)
        return std::nullopt;
    struct Shape
    {
        Box box;
        uint32_t area = 0;
    };
    std::vector<Shape> shapes;
    std::vector<uint8_t> seen(rgba.size(), 0);
    std::vector<uint32_t> stack;
    for (uint32_t start = 0; start < rgba.size(); start++)
    {
        if (seen[start] || !White(rgba[start]))
            continue;
        uint32_t x0 = width, y0 = height, x1 = 0, y1 = 0, area = 0;
        seen[start] = 1;
        stack.assign(1, start);
        while (!stack.empty())
        {
            const uint32_t at = stack.back(), x = at % width, y = at / width;
            stack.pop_back();
            area++;
            x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            const uint32_t next[4] = { x > 0 ? at - 1 : at, x + 1 < width ? at + 1 : at, y > 0 ? at - width : at,
                y + 1 < height ? at + width : at };
            for (uint32_t n : next)
                if (!seen[n] && White(rgba[n]))
                {
                    seen[n] = 1;
                    stack.push_back(n);
                }
        }
        shapes.push_back({ { x0, y0, x1 - x0 + 1, y1 - y0 + 1 }, area });
    }
    std::sort(shapes.begin(), shapes.end(), [](const Shape& a, const Shape& b) { return a.area > b.area; });
    const uint32_t least = uint32_t(rgba.size() / 200);
    if (shapes.size() < 2 || shapes[1].area < least || (shapes.size() > 2 && shapes[2].area * 5 > shapes[1].area * 3))
        return std::nullopt;
    Box a = shapes[0].box, b = shapes[1].box;
    // Numbers stand taller than wide, both about as tall.
    if (a.height < a.width || b.height < b.width || a.height * 4 > b.height * 5 || b.height * 4 > a.height * 5)
        return std::nullopt;
    if (b.x < a.x)
        std::swap(a, b);
    return std::make_pair(a, b);
}

void trapteam::markers::Paint(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height, const Box& box,
    const std::vector<float>& coverage, uint32_t margin)
{
    const uint32_t x0 = box.x > margin ? box.x - margin : 0, y0 = box.y > margin ? box.y - margin : 0;
    const uint32_t x1 = std::min(width, box.x + box.width + margin), y1 = std::min(height, box.y + box.height + margin);
    for (uint32_t y = y0; y < y1; y++)
        for (uint32_t x = x0; x < x1; x++)
            rgba[size_t(y) * width + x] &= 0xFFFFFF;
    for (uint32_t y = 0; y < box.height && box.y + y < height; y++)
        for (uint32_t x = 0; x < box.width && box.x + x < width; x++)
        {
            const float c = coverage.size() == size_t(box.width) * box.height ? coverage[size_t(y) * box.width + x] : 0;
            const uint32_t alpha = uint32_t(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
            rgba[size_t(box.y + y) * width + box.x + x] = alpha << 24 | 0xFFFFFF;
        }
}

trapteam::markers::Box trapteam::markers::Widened(const Box& box, uint32_t width, uint32_t imageWidth)
{
    if (width <= box.width || width > imageWidth)
        return box;
    const uint32_t grow = width - box.width, left = std::min(box.x, grow / 2);
    Box out = { box.x - left, box.y, width, box.height };
    if (out.x + out.width > imageWidth)
        out.x = imageWidth - out.width;
    return out;
}
