// Translates one set of invented PowerPC functions twice into a header for locals_test.cpp: once with every register in
// the context (full_*), once with the *_as_local options and the context functions (local_*), as the games are.
// No game code.
#include "recompiler.h"
#include <map>
#include <string>
#include <vector>

namespace
{
    constexpr uint32_t Blr = 0x4E800020, Bctr = 0x4E800420, Bctrl = 0x4E800421, Blrl = 0x4E800021;
    constexpr uint32_t MflrR12 = 0x7D8802A6;
    constexpr uint32_t SetJmp = 0x83F00000, LongJmp = 0x83F00100; // the config's addresses: host setjmp, longjmp

    constexpr uint32_t D(uint32_t op, uint32_t t, uint32_t a, int32_t displacement)
    {
        return (op << 26) | (t << 21) | (a << 16) | (uint32_t(displacement) & 0xFFFF);
    }
    constexpr uint32_t X(uint32_t xo, uint32_t t, uint32_t a, uint32_t b) // opcode 31's X and XO forms
    {
        return (31u << 26) | (t << 21) | (a << 16) | (b << 11) | (xo << 1);
    }
    constexpr uint32_t Li(uint32_t r, int32_t value) { return D(14, r, 0, value); }
    constexpr uint32_t Add(uint32_t d, uint32_t a, uint32_t b) { return X(266, d, a, b); }
    constexpr uint32_t Mt(uint32_t spr, uint32_t r) { return X(467, r, spr, 0); } // mtlr 8, mtctr 9
    constexpr uint32_t Fp(uint32_t xo, uint32_t d, uint32_t a, uint32_t b)
    {
        return (63u << 26) | (d << 21) | (a << 16) | (b << 11) | (xo << 1);
    }

    struct Body
    {
        std::string name;
        uint32_t address;
        std::vector<uint32_t> words;
        uint32_t Here() const { return address + uint32_t(words.size()) * 4; }
        Body& Put(std::initializer_list<uint32_t> list)
        {
            words.insert(words.end(), list);
            return *this;
        }
        Body& Branch(uint32_t target, bool link) // b, bl
        {
            return Put({ (18u << 26) | ((target - Here()) & 0x03FFFFFC) | (link ? 1u : 0u) });
        }
        Body& Address(uint32_t r, uint32_t target) // lis, ori
        {
            return Put({ D(15, r, 0, int32_t(target >> 16)), (24u << 26) | (r << 21) | (r << 16) | (target & 0xFFFF) });
        }
    };
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: ArkeyanXenonRecompLocalsGen <output header>\n");
        return 2;
    }
    std::vector<Body> bodies;
    std::map<std::string, uint32_t> at;
    auto add = [&](const std::string& name) -> Body& {
        uint32_t address = 0x83000000 + uint32_t(bodies.size()) * 0x100;
        at[name] = address;
        return bodies.emplace_back(Body{ name, address, {} });
    };
    // Every function is placed before the ones that call it, so each call's target is known.
    // The MSVC helpers: r30, r31 and lr (r12) below the caller's r1; the restore returns to the caller's caller.
    add("__savegprlr_30").Put({ D(62, 30, 1, -0x18), D(62, 31, 1, -0x10), D(36, 12, 1, -8), Blr });
    add("__restgprlr_30").Put({ D(58, 30, 1, -0x18), D(58, 31, 1, -0x10), D(32, 12, 1, -8), Mt(8, 12), Blr });
    auto prologue = [&](Body& body) -> Body& { // and f14, saved by hand
        body.Put({ MflrR12 }).Branch(at["__savegprlr_30"], true);
        return body.Put({ D(54, 14, 1, -0x20), D(37, 1, 1, -0x60) }); // stfd f14, -0x20(r1); stwu r1, -0x60(r1)
    };
    auto epilogue = [&](Body& body) -> Body& {
        body.Put({ D(14, 1, 1, 0x60), D(50, 14, 1, -0x20) });
        return body.Branch(at["__restgprlr_30"], false);
    };
    // A funclet: it reads its parent's r12 first (found by its prologue), then the parent's r30, r31 and f14.
    add("funclet").Put({ D(14, 3, 12, 5), Add(3, 3, 30), Add(3, 3, 31), Fp(21, 1, 1, 14), D(36, 3, 0, 0x100), Blr });
    // A __chkstk-like reader of r12 the prologue scan does not see: listed in the config (local_reads.py's way).
    add("chkstk").Put({ X(824, 12, 11, 4), Add(3, 3, 11), Blr }); // srawi r11, r12, 4; add r3, r3, r11
    // Locals, calling the funclet: its r12, r30, r31 and f14 must reach it.
    epilogue(prologue(add("locals_calls_funclet"))
            .Put({ Li(12, 200), Li(30, 70), Li(31, 80), Fp(72, 14, 0, 2) })
            .Branch(at["funclet"], true)
            .Put({ Add(3, 3, 30) }));
    // A context function from the config (an ABI one: what local_reads.py over-lists), calling a function with locals
    // that calls a context function: the inner store and reload must not lose what this one keeps in the context.
    epilogue(prologue(add("listed"))
            .Put({ Li(30, 50), Li(31, 60) })
            .Branch(at["locals_calls_funclet"], true)
            .Put({ Add(3, 3, 30), Add(3, 3, 31) }));
    // Never returns: it changes r31 (a local here), then longjmp.
    add("longjmps").Put({ Li(31, 33) }).Branch(LongJmp, true).Put({ Blr });

    std::vector<std::string> samples;
    auto sample = [&](const std::string& name) -> Body& {
        samples.push_back(name);
        return add(name);
    };
    epilogue(prologue(sample("direct_funclet"))
            .Put({ Li(12, 100), Li(30, 7), Li(31, 9), Fp(72, 14, 0, 2) })
            .Branch(at["funclet"], true)
            .Put({ D(14, 3, 3, 1) }));
    // locals -> context -> locals -> context, the outer one's r30 and r31 kept across.
    epilogue(prologue(sample("nested"))
            .Put({ Li(30, 3), Li(31, 4) })
            .Branch(at["listed"], true)
            .Put({ Add(3, 3, 30), Add(3, 3, 31) }));
    epilogue(prologue(sample("chkstk_r12")).Put({ Li(12, 0x200) }).Branch(at["chkstk"], true));
    sample("tail_listed").Put({ Li(3, 4) }).Branch(at["listed"], false);
    sample("tail_funclet").Put({ Li(12, 100) }).Branch(at["funclet"], false);
    // Indirect calls to a context function that keeps the ABI: through ctr, lr, and a bctr tail call. Not a funclet:
    // an indirect call stores no locals (docs/tools/toolchain/xenonrecomp.md, "Registers as locals").
    epilogue(prologue(sample("bctrl_listed"))
            .Put({ Li(30, 3) })
            .Address(11, at["listed"])
            .Put({ Mt(9, 11), Bctrl, Add(3, 3, 30) }));
    epilogue(prologue(sample("blrl_listed"))
            .Put({ Li(30, 3) })
            .Address(11, at["listed"])
            .Put({ Mt(8, 11), Blrl, Add(3, 3, 30) }));
    sample("bctr_listed").Address(11, at["listed"]).Put({ Mt(9, 11), Li(3, 5), Bctr });
    // setjmp, a callee that longjmps, and r31 read after: the value it had at setjmp (11), as the console's longjmp
    // puts the non-volatile registers back.
    {
        Body& body = prologue(sample("setjmp_longjmp")).Put({ Li(31, 11), Li(3, 0x400) }).Branch(SetJmp, true);
        const uint32_t bne = body.Here(), done = bne + 6 * 4;
        body.Put({ D(11, 0, 3, 0), (16u << 26) | (4 << 21) | (2 << 16) | ((done - bne - 4) & 0xFFFC) }); // cmpwi; bne
        body.Put({ Li(31, 22), Li(3, 0x400), Li(4, 1) }).Branch(at["longjmps"], true);
        epilogue(body.Put({ Add(3, 3, 31) }));
    }

    std::string out = "#define PPC_CONFIG_H_INCLUDED\n#include <ppc_context.h>\n\n";
    for (const bool locals : { false, true })
    {
        Recompiler recompiler;
        auto& config = recompiler.config;
        config.setJmpAddress = SetJmp;
        config.longJmpAddress = LongJmp;
        if (locals)
        {
            config.ctrAsLocalVariable = config.xerAsLocalVariable = config.reservedRegisterAsLocalVariable = true;
            config.crRegistersAsLocalVariables = config.nonArgumentRegistersAsLocalVariables = true;
            config.nonVolatileRegistersAsLocalVariables = true;
            config.contextFunctions = { at["chkstk"], at["listed"] };
        }
        const char* prefix = locals ? "local_" : "full_";
        for (const auto& body : bodies)
        {
            // The helpers keep their __save / __rest prefix, which the translator goes by.
            std::string name = body.name.starts_with("__") ? body.name + "_" + prefix : prefix + body.name;
            std::vector<uint8_t> bytes;
            for (uint32_t word : body.words)
                for (int i = 0; i < 4; i++)
                    bytes.push_back(uint8_t(word >> (24 - 8 * i)));
            // Kept alive by the image, which reads the code where it was mapped.
            static std::vector<std::vector<uint8_t>> code;
            auto& kept = code.emplace_back(std::move(bytes));
            recompiler.image.Map(name, body.address, uint32_t(kept.size()), SectionFlags_Code, kept.data());
            recompiler.image.symbols.emplace(name, body.address, kept.size(), Symbol_Function);
            recompiler.functions.emplace_back(body.address, kept.size());
        }
        recompiler.FindContextFunctions();
        if (locals && recompiler.contextFunctions.size() != 6) // helpers, funclet, the two listed, setjmp's caller
        {
            fprintf(stderr, "%zu context functions, 6 expected\n", recompiler.contextFunctions.size());
            return 1;
        }
        for (const auto& fn : recompiler.functions)
        {
            if (!recompiler.Recompile(fn))
            {
                fprintf(stderr, "0x%zX: not translated\n", fn.base);
                return 1;
            }
        }
        out += recompiler.out;
    }
    out += "struct LocalsTarget\n{\n\tuint32_t address;\n\tPPCFunc *full, *local;\n};\n";
    out += "static const LocalsTarget g_localsTargets[] = {\n";
    for (const auto& body : bodies)
    {
        std::string full = "full_" + body.name, local = "local_" + body.name;
        if (body.name.starts_with("__"))
            full = body.name + "_full_", local = body.name + "_local_";
        out += fmt::format("\t{{ 0x{:X}, {}, {} }},\n", body.address, full, local);
    }
    out += "};\nstruct LocalsSample\n{\n\tconst char* name;\n\tPPCFunc *full, *local;\n};\n";
    out += "static const LocalsSample g_localsSamples[] = {\n";
    for (const auto& name : samples)
        out += fmt::format("\t{{ \"{0}\", full_{0}, local_{0} }},\n", name);
    out += "};\n";
    std::ofstream(argv[1], std::ios::binary) << out;
    return 0;
}
