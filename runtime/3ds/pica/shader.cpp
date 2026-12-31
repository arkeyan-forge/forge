#include "gpu.h"
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstring>
#include <map>

// Four vertices to a vector: the compiler's own vectors, SSE2 and NEON alike.
namespace ctr::pica
{
    namespace
    {
        using Four = float __attribute__((vector_size(16)));
        using Mask = int32_t __attribute__((vector_size(16)));
        using Batch = Shader::Batch;

        Four Same(float v) { return Four{ v, v, v, v }; }
        Mask Same(uint32_t v) { return Mask{ int32_t(v), int32_t(v), int32_t(v), int32_t(v) }; }
        Four Choose(Mask mask, Four yes, Four no)
        {
            return std::bit_cast<Four>((mask & std::bit_cast<Mask>(yes)) | (~mask & std::bit_cast<Mask>(no)));
        }
        Four Flip(Four v, Mask signs) { return std::bit_cast<Four>(std::bit_cast<Mask>(v) ^ signs); }
        // The console's product: zero times anything, infinity included, is zero.
        Four Product(Four a, Four b)
        {
            const Four zero{};
            return std::bit_cast<Four>(std::bit_cast<Mask>(a * b) & ~((a == zero) | (b == zero)));
        }
        bool Any(Mask mask)
        {
            const auto halves = std::bit_cast<std::array<uint64_t, 2>>(mask);
            return (halves[0] | halves[1]) != 0;
        }
        template <typename F>
        Four Each(Four v, F f)
        {
            return Four{ f(v[0]), f(v[1]), f(v[2]), f(v[3]) };
        }
        Four Load(const float* row, unsigned vector)
        {
            Four v;
            std::memcpy(&v, row + size_t(vector) * 4, sizeof(v));
            return v;
        }
        void Store(float* row, unsigned vector, Four v) { std::memcpy(row + size_t(vector) * 4, &v, sizeof(v)); }

        constexpr Vec Ones{ 1, 1, 1, 1 };
        // Past the constants' words: the numbers one and zero.
        constexpr unsigned WordOne = 96 * 4, WordZero = WordOne + 1;
        // Rows of an instruction's own, past the results.
        constexpr unsigned Kept = Shader::Results + 64, Fetched = Kept + 4;
    }

// Windows has a function keep ten vector registers for its caller, more work than an operation.
#if defined(__x86_64__)
#define PICA_OPERATION __attribute__((sysv_abi))
#else
#define PICA_OPERATION
#endif

    struct Operation
    {
        void(PICA_OPERATION* run)(const Operation&, const float* constants, Batch&);
        uint8_t a[4]{}, b[4]{}; // rows
        uint32_t signs[3]{};
        uint16_t constant = 0; // in the program's
        uint8_t to = 0, code = 0;
    };

    struct Shader::Program
    {
        // Operations always run together, then where to go on.
        struct Block
        {
            enum End : uint8_t
            {
                Done,
                Failed,
                Choice
            };
            size_t first = 0, last = 0;
            End end = Failed;
            uint32_t condition = 0;      // the instruction
            unsigned yes = 0, no = 0; // the blocks after a choice
        };
        struct Constant
        {
            unsigned word;
            uint32_t sign;
        };
        std::vector<Operation> operations;
        std::vector<Block> blocks;
        std::vector<Constant> constants;
        std::vector<uint8_t> cleared; // the rows that must hold zeros first
        uint32_t inputs = 0;
    };

    namespace
    {
        // ---- The operations ---------------------------------------------------------------------------------------

        // A plain sum of products is the console's too, unless it is zero (its sign) or not a number (zero times
        // infinity): then each product is made as the console does.
        template <unsigned Terms, bool Constant>
        PICA_OPERATION void Dot(const Operation& o, const float* constants, Batch& s)
        {
            const float *a[4], *b[4];
            Four k[4];
            for (unsigned i = 0; i < Terms; ++i)
            {
                a[i] = s.rows[o.a[i]].data();
                b[i] = s.rows[o.b[i]].data();
                k[i] = Constant ? Same(constants[o.constant + i]) : Four{};
            }
            const Mask signs = Same(o.signs[0]);
            const Four zero{};
            float* to = s.rows[o.to].data();
            for (unsigned v = 0, vectors = s.vectors; v < vectors; ++v)
            {
                const auto left = [&](unsigned i) { return Constant ? k[i] : Load(a[i], v); };
                Four sum = left(0) * Load(b[0], v);
                for (unsigned i = 1; i < Terms; ++i)
                    sum += left(i) * Load(b[i], v);
                if (Any(~((sum < zero) | (sum > zero)))) [[unlikely]]
                {
                    sum = Product(Flip(left(0), signs), Load(b[0], v));
                    for (unsigned i = 1; i < Terms; ++i)
                        sum += Product(Flip(left(i), signs), Load(b[i], v));
                    Store(to, v, sum);
                }
                else
                    Store(to, v, Flip(sum, signs));
            }
        }

        // `F` of the rows a[0] to a[2], but for operand `Constant`, a constant of the program.
        template <auto F, unsigned Constant>
        PICA_OPERATION void Apply(const Operation& o, const float* constants, Batch& s)
        {
            const Four k = Constant < 3 ? Same(constants[o.constant]) : Four{};
            const float *a = s.rows[o.a[0]].data(), *b = s.rows[o.a[1]].data(), *c = s.rows[o.a[2]].data();
            const Mask signs[3] = { Same(o.signs[0]), Same(o.signs[1]), Same(o.signs[2]) };
            float* to = s.rows[o.to].data();
            for (unsigned v = 0, vectors = s.vectors; v < vectors; ++v)
                Store(to, v,
                    F(Constant == 0 ? k : Flip(Load(a, v), signs[0]), Constant == 1 ? k : Flip(Load(b, v), signs[1]),
                        Constant == 2 ? k : Flip(Load(c, v), signs[2])));
        }
        constexpr Four Copy(Four a, Four, Four) { return a; }
        Four Add(Four a, Four b, Four) { return a + b; }
        Four Multiply(Four a, Four b, Four) { return Product(a, b); }
        Four MultiplyAdd(Four a, Four b, Four c) { return Product(a, b) + c; }
        Four AtLeast(Four a, Four b, Four) { return Choose(a >= b, Same(1.0f), Four{}); }
        Four Less(Four a, Four b, Four) { return Choose(a < b, Same(1.0f), Four{}); }
        Four Greatest(Four a, Four b, Four) { return Choose(a < b, b, a); }
        Four Smallest(Four a, Four b, Four) { return Choose(b < a, b, a); }
        Four Positive(Four a, Four, Four) { return Choose(a < Four{}, Four{}, a); }
        Four Exponent(Four a, Four, Four)
        {
            return Each(a, [](float v) { return std::clamp(v, -127.9961f, 127.9961f); });
        }
        Four Power(Four a, Four, Four)
        {
            return Each(a, [](float v) { return std::exp2(v); });
        }
        Four Logarithm(Four a, Four, Four)
        {
            return Each(a, [](float v) { return std::log2(v); });
        }
        Four Floor(Four a, Four, Four)
        {
#if __has_builtin(__builtin_elementwise_floor)
            return __builtin_elementwise_floor(a);
#else
            return Each(a, [](float v) { return std::floor(v); });
#endif
        }
        Four Inverse(Four a, Four, Four) { return Same(1.0f) / a; }
        Four InverseRoot(Four a, Four, Four)
        {
#if __has_builtin(__builtin_elementwise_sqrt)
            return Same(1.0f) / __builtin_elementwise_sqrt(a);
#else
            return Same(1.0f) / Each(a, [](float v) { return std::sqrt(v); });
#endif
        }

        // comparison[to] gets the vertices where a[0] compares with a[1] as `code` says.
        template <auto, unsigned Constant>
        PICA_OPERATION void Compare(const Operation& o, const float* constants, Batch& s)
        {
            const Four k = Constant < 3 ? Same(constants[o.constant]) : Four{};
            unsigned met = 0;
            for (unsigned v = 0; v < s.vectors; ++v)
            {
                const Four a = Constant == 0 ? k : Flip(Load(s.rows[o.a[0]].data(), v), Same(o.signs[0])),
                           b = Constant == 1 ? k : Flip(Load(s.rows[o.a[1]].data(), v), Same(o.signs[1]));
                Mask mask;
                switch (o.code)
                {
                case 0: mask = a == b; break;
                case 1: mask = a != b; break;
                case 2: mask = a < b; break;
                case 3: mask = a <= b; break;
                case 4: mask = a > b; break;
                case 5: mask = a >= b; break;
                default: mask = Same(~0u); break;
                }
                for (unsigned i = 0; i < 4; ++i)
                    met |= unsigned(mask[i] & 1) << (v * 4 + i);
            }
            s.comparison[o.to] = met;
        }
        template <auto, unsigned Constant>
        PICA_OPERATION void SetAddress(const Operation& o, const float* constants, Batch& s)
        {
            for (unsigned i = 0; i < s.vectors * 4; ++i)
            {
                const float v = Constant == 0
                                    ? constants[o.constant]
                                    : std::bit_cast<float>(std::bit_cast<uint32_t>(s.rows[o.a[0]][i]) ^ o.signs[0]);
                s.address[o.to][i] = std::isfinite(v) ? int32_t(std::clamp(v, -32768.0f, 32767.0f)) : 0;
            }
        }
        // The four rows from `to` get the constant `constant` places before an address register, `code`, of each vertex.
        PICA_OPERATION void Fetch(const Operation& o, const float*, Batch& s)
        {
            float* to = s.rows[o.to].data();
            for (unsigned v = 0; v < s.vectors; ++v)
            {
                Four vertex[4];
                for (unsigned i = 0; i < 4; ++i)
                {
                    const int32_t offset = s.address[o.code][size_t(v) * 4 + i];
                    const unsigned uniform =
                        (o.constant + (offset < -128 || offset > 127 ? 0u : unsigned(offset))) & 127;
                    vertex[i] = std::bit_cast<Four>(uniform < 96 ? s.shader->floats[uniform] : Ones);
                }
                const Four xy = __builtin_shufflevector(vertex[0], vertex[1], 0, 4, 1, 5),
                           xyHigh = __builtin_shufflevector(vertex[0], vertex[1], 2, 6, 3, 7),
                           zw = __builtin_shufflevector(vertex[2], vertex[3], 0, 4, 1, 5),
                           zwHigh = __builtin_shufflevector(vertex[2], vertex[3], 2, 6, 3, 7);
                Store(to, v, __builtin_shufflevector(xy, zw, 0, 1, 4, 5));
                Store(to + Shader::Width, v, __builtin_shufflevector(xy, zw, 2, 3, 6, 7));
                Store(to + Shader::Width * 2, v, __builtin_shufflevector(xyHigh, zwHigh, 0, 1, 4, 5));
                Store(to + Shader::Width * 3, v, __builtin_shufflevector(xyHigh, zwHigh, 2, 3, 6, 7));
            }
        }

        struct Descriptor
        {
            uint32_t signs[3];
            unsigned select[3][4];
            bool write[4];
            explicit Descriptor(uint32_t value)
            {
                for (unsigned slot = 0; slot < 3; ++slot)
                {
                    const unsigned shift = 4 + slot * 9;
                    signs[slot] = (value >> shift) & 1 ? 0x80000000u : 0;
                    for (unsigned i = 0; i < 4; ++i)
                        select[slot][i] = (value >> (shift + 7 - i * 2)) & 3;
                }
                for (unsigned i = 0; i < 4; ++i)
                    write[i] = (value & (8 >> i)) != 0;
            }
        };
        // Whether the vertices' comparisons choose the instruction's branch, a bit each.
        unsigned Condition(uint32_t word, const unsigned* comparison)
        {
            const unsigned x = (word >> 25) & 1 ? comparison[0] : ~comparison[0],
                           y = (word >> 24) & 1 ? comparison[1] : ~comparison[1];
            switch ((word >> 22) & 3)
            {
            case 0: return x | y;
            case 1: return x & y;
            case 2: return x;
            default: return y;
            }
        }
    }

    // ---- From the instructions to the operations ---------------------------------------------------------------------

    struct Translation
    {
        const Shader& shader;
        Shader::Program& program;
        Translation(const Shader& from, Shader::Program& to) : shader(from), program(to) {}

        // Where the program is, for all that is known before it runs: two paths that meet there go on as one.
        struct Frame
        {
            unsigned end, resume, start, remaining;
            int increment, savedLoop;
            bool loop;
            auto operator<=>(const Frame&) const = default;
        };
        struct Place
        {
            unsigned pc = 0;
            int loop = 0;
            std::vector<Frame> stack;
            auto operator<=>(const Place&) const = default;
        };
        std::map<Place, unsigned> known;
        std::vector<std::pair<Place, unsigned>> pending;
        std::bitset<Shader::Rows> written; // since the start of the program or of the block

        struct Operand
        {
            bool constant = false;
            unsigned first = 0; // row of its x, or constant register
            const unsigned* select = nullptr;
            uint32_t sign = 0;
        };

        unsigned At(const Place& place)
        {
            const auto [it, fresh] = known.try_emplace(place, unsigned(program.blocks.size()));
            if (fresh)
            {
                program.blocks.emplace_back();
                pending.emplace_back(place, it->second);
            }
            return it->second;
        }

        uint8_t Read(unsigned row)
        {
            if (row < 64)
                program.inputs |= 1u << (row / 4);
            else if (!written[row] && std::ranges::find(program.cleared, row) == program.cleared.end())
                program.cleared.push_back(uint8_t(row));
            return uint8_t(row);
        }
        uint16_t Constant(unsigned word, uint32_t sign)
        {
            program.constants.push_back({ word, sign });
            return uint16_t(program.constants.size() - 1);
        }
        static unsigned Word(const Operand& o, unsigned component)
        {
            return o.first < 96 ? o.first * 4 + o.select[component] : WordOne;
        }

        Operand Source(uint32_t id, unsigned relative, const Descriptor& d, unsigned slot, int loop)
        {
            Operand o{ false, id * 4, d.select[slot], d.signs[slot] };
            if (id < 32)
                return o;
            if (relative == 0 || relative == 3)
            {
                const int offset = relative == 0 || loop < -128 || loop > 127 ? 0 : loop;
                o.constant = true;
                o.first = (id - 32 + unsigned(offset)) & 127;
                return o;
            }
            o.first = Fetched + slot * 4;
            program.operations.push_back(
                { .run = Fetch, .constant = uint16_t(id - 32), .to = uint8_t(o.first), .code = uint8_t(relative - 1) });
            for (unsigned i = 0; i < 4; ++i)
                written.set(o.first + i);
            return o;
        }

        // An operation on one component of each operand, one of which at most is a constant.
        template <auto F>
        Operation Component(std::initializer_list<std::pair<const Operand*, unsigned>> operands)
        {
            return Fill({ Apply<F, 0>, Apply<F, 1>, Apply<F, 2>, Apply<F, 3> }, operands);
        }
        Operation Fill(const std::array<decltype(Operation::run), 4>& kinds,
            std::initializer_list<std::pair<const Operand*, unsigned>> operands)
        {
            Operation made{ .run = kinds[3] };
            unsigned i = 0;
            for (const auto& [operand, component] : operands)
            {
                if (operand->constant)
                {
                    made.run = kinds[i];
                    made.constant = Constant(Word(*operand, component), operand->sign);
                }
                else
                {
                    made.a[i] = Read(operand->first + operand->select[component]);
                    made.signs[i] = operand->sign;
                }
                ++i;
            }
            return made;
        }
        Operation Number(unsigned word)
        {
            Operation made{ .run = Apply<Copy, 0> };
            made.constant = Constant(word, 0);
            return made;
        }

        template <unsigned Terms>
        Operation Products(Operand a, Operand b)
        {
            if (b.constant)
                std::swap(a, b);
            Operation made{ .run = a.constant ? Dot<Terms, true> : Dot<Terms, false> };
            for (unsigned i = 0; i < Terms; ++i)
            {
                if (!a.constant)
                    made.a[i] = Read(a.first + a.select[i]);
                else if (const uint16_t at = Constant(Word(a, i), a.sign ^ b.sign); i == 0)
                    made.constant = at;
                made.b[i] = Read(b.first + b.select[i]);
            }
            made.signs[0] = a.constant ? 0 : a.sign ^ b.sign;
            return made;
        }

        void Emit(Operation made, unsigned row)
        {
            made.to = uint8_t(row);
            program.operations.push_back(made);
            written.set(row);
        }
        // The components `d` writes of register `to`, an operation each.
        void Write(const Descriptor& d, unsigned to, const std::array<Operation, 4>& made)
        {
            // An instruction reads all of its operands first: a component a later one reads waits aside.
            bool aside[4]{};
            for (unsigned i = 0; i < 4; ++i)
                for (unsigned later = i + 1; later < 4; ++later)
                    aside[i] |= d.write[i] && d.write[later] &&
                                std::ranges::find(made[later].a, uint8_t(to + i)) != std::end(made[later].a);
            for (unsigned i = 0; i < 4; ++i)
                if (d.write[i])
                    Emit(made[i], aside[i] ? Kept + i : to + i);
            for (unsigned i = 0; i < 4; ++i)
                if (aside[i])
                    Emit({ .run = Apply<Copy, 3>, .a = { uint8_t(Kept + i) } }, to + i);
        }
        // One result in every component `d` writes.
        void Spread(const Descriptor& d, unsigned to, const Operation& made)
        {
            const unsigned first = unsigned(std::ranges::find(d.write, true) - std::begin(d.write));
            if (first == 4)
                return;
            Emit(made, to + first);
            for (unsigned i = first + 1; i < 4; ++i)
                if (d.write[i])
                    Emit({ .run = Apply<Copy, 3>, .a = { uint8_t(to + first) } }, to + i);
        }

        // An instruction that computes. False when it is none.
        bool Compute(uint32_t word, int loop)
        {
            const uint32_t op = word >> 26;
            const unsigned relative = (word >> (op >= 0x30 ? 22 : 19)) & 3;
            if (op >= 0x30)
            {
                const Descriptor d(shader.m_descriptors[word & 31]);
                const bool inverted = op < 0x38; // the constant third, not second
                const Operand a = Source((word >> 17) & 31, 0, d, 0, loop),
                              b = Source((word >> (inverted ? 12 : 10)) & (inverted ? 31 : 127),
                                  inverted ? 0 : relative, d, 1, loop),
                              c = Source((word >> 5) & (inverted ? 127 : 31), inverted ? relative : 0, d, 2, loop);
                std::array<Operation, 4> made{};
                for (unsigned i = 0; i < 4; ++i)
                    if (d.write[i])
                        made[i] = Component<MultiplyAdd>({ { &a, i }, { &b, i }, { &c, i } });
                Write(d, Target((word >> 24) & 31), made);
                return true;
            }
            const Descriptor d(shader.m_descriptors[word & 127]);
            const bool inverted = op >= 0x18 && op <= 0x1b; // the constant second, not first
            const Operand a =
                Source((word >> (inverted ? 14 : 12)) & (inverted ? 31 : 127), inverted ? 0 : relative, d, 0, loop);
            const bool two = op <= 4 || (op >= 8 && op <= 10) || op == 12 || op == 13 || inverted || op >= 0x2e;
            const Operand b =
                two ? Source((word >> 7) & (inverted ? 127 : 31), inverted ? relative : 0, d, 1, loop) : Operand{};
            const unsigned to = Target((word >> 21) & 31);
            const auto components = [&](auto make) {
                std::array<Operation, 4> made{};
                for (unsigned i = 0; i < 4; ++i)
                    if (d.write[i])
                        made[i] = make(i);
                Write(d, to, made);
            };
            switch (op)
            {
            case 0: components([&](unsigned i) { return Component<Add>({ { &a, i }, { &b, i } }); }); break;
            case 1: Spread(d, to, Products<3>(a, b)); break;
            case 2: Spread(d, to, Products<4>(a, b)); break;
            case 3:
            case 0x18:
                Emit(Products<3>(a, b), Kept);
                {
                    static constexpr unsigned X[4]{};
                    const Operand sum{ false, Kept, X, 0 };
                    Spread(d, to, Component<Add>({ { &sum, 0 }, { &b, 3 } }));
                }
                break;
            case 4:
            case 0x19:
                components([&](unsigned i) {
                    return i == 0   ? Number(WordOne)
                           : i == 1 ? Component<Multiply>({ { &a, 1 }, { &b, 1 } })
                           : i == 2 ? Component<Copy>({ { &a, 2 } })
                                    : Component<Copy>({ { &b, 3 } });
                });
                break;
            case 5: Spread(d, to, Component<Power>({ { &a, 0 } })); break;
            case 6: Spread(d, to, Component<Logarithm>({ { &a, 0 } })); break;
            case 7:
                Comparison(0, 5, a, 0, nullptr);
                Comparison(1, 5, a, 3, nullptr);
                components([&](unsigned i) {
                    return i == 1   ? Component<Exponent>({ { &a, 1 } })
                           : i == 2 ? Number(WordZero)
                                    : Component<Positive>({ { &a, i } });
                });
                break;
            case 8: components([&](unsigned i) { return Component<Multiply>({ { &a, i }, { &b, i } }); }); break;
            case 9:
            case 0x1a: components([&](unsigned i) { return Component<AtLeast>({ { &a, i }, { &b, i } }); }); break;
            case 10:
            case 0x1b: components([&](unsigned i) { return Component<Less>({ { &a, i }, { &b, i } }); }); break;
            case 11: components([&](unsigned i) { return Component<Floor>({ { &a, i } }); }); break;
            case 12: components([&](unsigned i) { return Component<Greatest>({ { &a, i }, { &b, i } }); }); break;
            case 13: components([&](unsigned i) { return Component<Smallest>({ { &a, i }, { &b, i } }); }); break;
            case 14: Spread(d, to, Component<Inverse>({ { &a, 0 } })); break;
            case 15: Spread(d, to, Component<InverseRoot>({ { &a, 0 } })); break;
            case 18:
                for (unsigned i = 0; i < 2; ++i)
                    if (d.write[i])
                    {
                        Operation made =
                            Fill({ SetAddress<Copy, 0>, nullptr, nullptr, SetAddress<Copy, 3> }, { { &a, i } });
                        made.to = uint8_t(i);
                        program.operations.push_back(made);
                    }
                break;
            case 19: components([&](unsigned i) { return Component<Copy>({ { &a, i } }); }); break;
            case 0x2e:
            case 0x2f:
                Comparison(0, (word >> 24) & 7, a, 0, &b);
                Comparison(1, (word >> 21) & 7, a, 1, &b);
                break;
            default: return false;
            }
            return true;
        }
        static unsigned Target(unsigned id) { return id < 16 ? Shader::Results + id * 4 : id * 4; }
        void Comparison(unsigned which, unsigned code, const Operand& a, unsigned component, const Operand* b)
        {
            Operation made;
            if (b != nullptr)
                made = Fill({ Compare<Copy, 0>, Compare<Copy, 1>, nullptr, Compare<Copy, 3> },
                    { { &a, component }, { b, component } });
            else
            {
                // With zero: when `a` is a constant too, it goes through a row.
                Operand row = a;
                static constexpr unsigned Straight[4] = { 0, 1, 2, 3 };
                if (a.constant)
                {
                    Emit(Component<Copy>({ { &a, component } }), Kept + component);
                    row = { false, Kept, Straight, 0 };
                }
                made = Fill({ nullptr, nullptr, nullptr, Compare<Copy, 1> }, { { &row, component } });
                made.constant = Constant(WordZero, 0);
            }
            made.to = uint8_t(which);
            made.code = uint8_t(code);
            program.operations.push_back(made);
        }

        // An instruction that says where to go on, taken or not. False when the program fails there.
        bool Go(Place& place, uint32_t word, bool taken) const
        {
            const uint32_t op = word >> 26;
            const unsigned target = (word >> 10) & 4095, length = word & 255;
            auto& stack = place.stack;
            switch (op)
            {
            case 0x20:
            case 0x23:
                if (!taken)
                    return true;
                while (!stack.empty() && !stack.back().loop)
                    stack.pop_back();
                if (stack.empty())
                    return false;
                place.pc = stack.back().resume;
                place.loop = stack.back().savedLoop;
                stack.pop_back();
                return true;
            case 0x21: return true;
            case 0x2c:
            case 0x2d:
                if (taken)
                    place.pc = target;
                return true;
            case 0x24:
            case 0x25:
            case 0x26:
            case 0x27:
            case 0x28:
            case 0x29: break;
            default: return false; // not a vertex program's
            }
            if (stack.size() == 32)
                return false;
            if (op == 0x29)
            {
                const auto& integer = shader.integers[(word >> 22) & 3];
                stack.push_back(
                    { target + 1, target + 1, place.pc, unsigned(integer[0]) + 1, integer[2], place.loop, true });
                place.loop = integer[1];
            }
            else if (op == 0x27 || op == 0x28)
            {
                if (taken)
                    stack.push_back({ target, target + length, 0, 0, 0, 0, false });
                else
                    place.pc = target;
            }
            else if (taken)
            {
                stack.push_back({ target + length, place.pc, 0, 0, 0, 0, false });
                place.pc = target;
            }
            return true;
        }
        static void Leave(Place& place)
        {
            auto& stack = place.stack;
            while (!stack.empty() && place.pc == stack.back().end)
            {
                Frame& f = stack.back();
                if (f.loop)
                {
                    place.loop += f.increment;
                    if (--f.remaining)
                    {
                        place.pc = f.start;
                        return;
                    }
                    place.loop = f.savedLoop;
                }
                place.pc = f.resume;
                stack.pop_back();
            }
        }

        void Block(Place place, Shader::Program::Block& block)
        {
            using Program = Shader::Program;
            // A program past these limits has a loop that does not end. The constants' numbers fit 16 bits, at most four
            // of them for an operation.
            constexpr size_t MostOperations = 16000;
            for (unsigned steps = 0; steps < 65536 && program.operations.size() < MostOperations; ++steps)
            {
                Leave(place);
                if (place.pc >= shader.m_code.size())
                    return;
                const uint32_t word = shader.m_code[place.pc++], op = word >> 26;
                if (op == 0x22)
                {
                    block.end = Program::Block::Done;
                    return;
                }
                if (op < 0x20 || op >= 0x2e)
                {
                    if (!Compute(word, place.loop))
                        return;
                    continue;
                }
                if (op == 0x23 || op == 0x25 || op == 0x28 || op == 0x2c)
                {
                    // The program may fail on one side alone.
                    const Place nowhere{ unsigned(shader.m_code.size()), 0, {} };
                    m_no = place;
                    m_yes = Go(place, word, true) ? place : nowhere;
                    if (!Go(m_no, word, false))
                        m_no = nowhere;
                    block.condition = word;
                    block.end = Program::Block::Choice;
                    return;
                }
                const bool uniform = (shader.booleans >> ((word >> 22) & 15)) & 1;
                if (!Go(place, word, op == 0x2d ? uniform != bool(word & 1) : uniform || op == 0x20 || op == 0x24))
                    return;
            }
        }
        Place m_yes, m_no;

        void All(uint32_t entry)
        {
            At({ entry, 0, {} });
            std::bitset<Shader::Rows> always; // what the first block writes, before any other
            while (!pending.empty())
            {
                const auto [place, index] = std::move(pending.back());
                pending.pop_back();
                Shader::Program::Block block;
                block.first = program.operations.size();
                written = always;
                if (program.blocks.size() < 4096)
                    Block(place, block);
                block.last = program.operations.size();
                if (block.end == Shader::Program::Block::Choice)
                {
                    block.yes = At(m_yes);
                    block.no = At(m_no);
                }
                if (block.end == Shader::Program::Block::Done)
                    for (unsigned row = Shader::Results; row < Kept; ++row)
                        Read(row);
                if (index == 0)
                    always = written;
                program.blocks[index] = block;
            }
        }
    };

    Shader::Shader() = default;
    Shader::~Shader() = default;

    void Shader::SetDescriptor(unsigned index, uint32_t value)
    {
        m_changed |= m_descriptors[index & 127] != value;
        m_descriptors[index & 127] = value;
    }

    void Shader::SetCode(unsigned index, uint32_t word)
    {
        index &= 4095;
        m_changed |= m_code[index] != word;
        m_code[index] = word;
        m_codeEnd = std::max(m_codeEnd, index + 1);
    }

    uint32_t Shader::Prepare(uint32_t entry)
    {
        const auto mix = [](uint64_t hash, uint64_t word) {
            return (std::rotl(hash, 23) ^ word) * 0x9E3779B97F4A7C15ull;
        };
        if (m_changed)
        {
            m_changed = false;
            m_codeHash = m_codeEnd;
            for (unsigned i = 0; i < m_codeEnd; ++i)
                m_codeHash = mix(m_codeHash, m_code[i]);
            for (const uint32_t descriptor : m_descriptors)
                m_codeHash = mix(m_codeHash, descriptor);
        }
        const uint64_t key =
            mix(mix(m_codeHash, uint64_t(entry) << 32 | booleans), std::bit_cast<std::array<uint64_t, 2>>(integers)[0]);
        const uint64_t whole = mix(key, std::bit_cast<std::array<uint64_t, 2>>(integers)[1]);
        // What is left in the code memory of longer programs is in the key too: the same one comes back under new keys.
        if (m_programs.size() >= MostPrograms)
            m_programs.clear();
        auto& program = m_programs[whole ^ whole >> 32];
        if (program == nullptr)
        {
            program = std::make_unique<Program>();
            Translation(*this, *program).All(entry);
        }
        m_program = program.get();
        m_constants.resize(m_program->constants.size());
        const float* const words = floats[0].data();
        for (size_t i = 0; i < m_constants.size(); ++i)
        {
            const auto [word, sign] = m_program->constants[i];
            m_constants[i] = word < WordOne
                                 ? std::bit_cast<float>(std::bit_cast<uint32_t>(words[word]) ^ sign)
                                 : std::bit_cast<float>(std::bit_cast<uint32_t>(word == WordOne ? 1.0f : 0.0f) ^ sign);
        }
        return m_program->inputs;
    }

    unsigned Shader::Run(Batch& batch, unsigned count) const
    {
        batch.vectors = (count + 3) / 4;
        batch.steps = 0;
        batch.shader = this;
        batch.comparison[0] = batch.comparison[1] = 0;
        batch.address[0] = batch.address[1] = {};
        for (const unsigned row : m_program->cleared)
            batch.rows[row] = {};
        return Run(batch, 0, (1u << count) - 1);
    }

    unsigned Shader::Run(Batch& batch, unsigned block, unsigned vertices) const
    {
        for (;;)
        {
            const Program::Block& b = m_program->blocks[block];
            const Operation* const operations = m_program->operations.data();
            for (size_t i = b.first; i < b.last; ++i)
                operations[i].run(operations[i], m_constants.data(), batch);
            if (b.end != Program::Block::Choice)
                return b.end == Program::Block::Done ? vertices : 0;
            if (++batch.steps == 65536)
                return 0;
            const unsigned met = Condition(b.condition, batch.comparison) & vertices;
            if (met == 0 || met == vertices)
            {
                block = met == 0 ? b.no : b.yes;
                continue;
            }
            // The vertices part: those of one branch to its end, then the others.
            Batch other = batch;
            const unsigned ran = Run(other, b.yes, met) | Run(batch, b.no, vertices & ~met);
            for (unsigned row = Results; row < Kept; ++row)
                for (unsigned i = 0; i < Width; ++i)
                    if (met & (1u << i))
                        batch.rows[row][i] = other.rows[row][i];
            return ran;
        }
    }
}
#undef PICA_OPERATION
