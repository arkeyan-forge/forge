// The ARM translator, run on invented code: each sample of arm_samples.inc must end in the state an ARM processor ends
// in, and a small library (sample_library.s) must load, translate, compile and run.
#include "arm_samples.h"
#include "arm_translate.h"
#include "arm_writer.h"
#include "arm_recomp_shared.h"
#include "ctr_image.h"
#include <format>
#include "elf_image.h"
#include "sample_state.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;

namespace
{
    struct Sample
    {
        const char* name;
        std::vector<uint32_t> words;
        uint64_t checksum;
    };
    const Sample g_samples[] = {
#include "arm_samples.inc"
    };
    const uint8_t g_library[] = {
#include "sample_library.inc"
    };
    const uint8_t g_library2[] = {
#include "sample_library_2.inc"
    };
    const uint8_t g_library3[] = {
#include "sample_library_3.inc"
    };
    const uint8_t g_thumb[] = {
#include "sample_thumb.inc"
    };
    const uint8_t g_object[] = {
#include "sample_object.inc"
    };
    int g_failures = 0;
    jmp_buf g_trap, g_jump;
    ArmContext g_jumpContext;
    std::string g_lastImport;

    void Expect(bool condition, const std::string& what)
    {
        if (condition)
            return;
        printf("FAIL %s\n", what.c_str());
        g_failures++;
    }

    void TestSamples()
    {
        using namespace armsample;
        std::vector<uint8_t> guest(Memory + MemorySize);
        for (size_t i = 0; i < std::size(g_samples); i++)
        {
            const Sample& sample = g_samples[i];
            uint64_t sum = ChecksumStart;
            for (int start = 0; start < States; start++)
            {
                State state;
                Start(start, sample.words.data(), int(sample.words.size()), state, guest.data() + Memory);
                ArmContext ctx{};
                memcpy(ctx.r, state.r, sizeof state.r);
                memcpy(ctx.vfp.w, state.vfp, sizeof state.vfp);
                ctx.r[13] = state.flags; // sample_gen.cpp: the flags go in and out through r13
                g_sampleFunctions[i](ctx, guest.data());
                memcpy(state.r, ctx.r, sizeof state.r);
                memcpy(state.vfp, ctx.vfp.w, sizeof state.vfp);
                state.flags = ctx.r[13] << 28;
                sum = Checksum(sum, state, guest.data() + Memory);
            }
            Expect(sum == sample.checksum, sample.name);
        }
        printf("%zu samples\n", std::size(g_samples));
    }

    // swp: no sample, the processors that have NEON refuse it.
    void TestSwap()
    {
        alignas(4) uint8_t memory[] = { 1, 2, 3, 4 };
        Expect(arm::Swap<uint32_t>(memory, 0, 0xA0B0C0D0) == 0x04030201 && memory[3] == 0xA0, "swp");
        Expect(arm::Swap<uint8_t>(memory, 1, 0x155) == 0xC0 && memory[1] == 0x55 && memory[2] == 0xB0, "swpb");
        Expect(armrecomp::Writer::Known(0xE1010093) && !armrecomp::Writer::Known(0xE1110093), "swp's encoding");
    }

    // Two cores taking the 3DS SDK's lock (ldrex and strex, no barrier: 1 free, negative held) around plain accesses.
    void TestExclusiveLock()
    {
        alignas(4) uint8_t memory[16] = {};
        arm::Store<uint32_t>(memory, 0, 1);
        constexpr uint32_t Rounds = 500000;
        auto work = [&memory] {
            ArmContext ctx{};
            for (uint32_t i = 0; i < Rounds; ++i)
            {
                for (int32_t v = 0; v <= 0 || arm::StoreExclusive<uint32_t>(ctx, memory, 0, uint32_t(-v)) != 0;)
                    v = int32_t(arm::LoadExclusive<uint32_t>(ctx, memory, 0));
                arm::Store<uint32_t>(memory, 4, arm::Load<uint32_t>(memory, 4) + 1);
                arm::Store<uint32_t>(memory, 8, arm::Load<uint32_t>(memory, 8) + 3);
                for (bool released = false; !released;)
                    released = arm::StoreExclusive<uint32_t>(ctx, memory, 0,
                                   uint32_t(-int32_t(arm::LoadExclusive<uint32_t>(ctx, memory, 0)))) == 0;
            }
        };
        std::thread a(work), b(work);
        a.join();
        b.join();
        Expect(arm::Load<uint32_t>(memory, 4) == 2 * Rounds && arm::Load<uint32_t>(memory, 8) == 6 * Rounds,
            "what an exclusive lock guards is not lost between two cores");
    }

    void TestThumbDecoder()
    {
        using namespace armrecomp;
        struct Encoding
        {
            uint16_t half;
            uint32_t arm;
        };
        constexpr Encoding encodings[] = { { 0x0048, 0xE1B00081 }, { 0x1888, 0xE0910002 }, { 0x1E48, 0xE2510001 },
            { 0x20FF, 0xE3B000FF }, { 0x2800, 0xE3500000 }, { 0x4148, 0xE0B00001 }, { 0x4248, 0xE2710000 },
            { 0x4348, 0xE0100190 }, { 0x4480, 0xE0888000 }, { 0x4680, 0xE1A08000 }, { 0x4801, 0xE59F0004 },
            { 0x5608, 0xE19100D0 }, { 0x6008, 0xE5810000 }, { 0x8808, 0xE1D100B0 }, { 0x9801, 0xE59D0004 },
            { 0xA001, 0xE28F0F01 }, { 0xB081, 0xE24DDF01 }, { 0xB510, 0xE92D4010 }, { 0xBD10, 0xE8BD8010 },
            { 0xB248, 0xE6AF0071 }, { 0xBA08, 0xE6BF0F31 }, { 0xC103, 0xE8A10003 }, { 0xDF32, 0xEF000032 } };
        for (const auto& encoding : encodings)
        {
            const auto instruction = DecodeThumb(encoding.half, 0, 0x1002);
            Expect(instruction.kind == ThumbInstruction::Common && instruction.word == encoding.arm,
                "Thumb operands and flag-setting re-encoding " + std::to_string(encoding.half));
        }
        for (uint32_t h = 0; h <= 0xFFFF; h++)
        {
            const auto instruction = DecodeThumb(uint16_t(h), 0, 0x1002);
            if (instruction.kind == ThumbInstruction::Common && (h & 0xFF00) != 0xDF00)
                Expect(
                    Writer::Known(instruction.word), "Thumb common instruction has an ARM writer " + std::to_string(h));
        }
        Expect(DecodeThumb(0xE7FE, 0, 0x1002).target == 0x1002, "Thumb negative branch displacement");
        Expect(DecodeThumb(0xF7FF, 0xFFFE, 0x1002).target == 0x1003, "Thumb negative BL pair");
        Expect(DecodeThumb(0xF000, 0xE800, 0x1002).target == 0x1004, "Thumb BLX aligns its pc base");
        Expect(DecodeThumb(0xF400, 0xE000, 0x1000002).target == 0x800004 &&
                   DecodeThumb(0xF000, 0xD000, 0x1000).target == 0xC01005,
            "Thumb BLX and BL past 4 MB");
        Expect(DecodeThumb(0xF000, 0xE801, 0x1002).kind == ThumbInstruction::Invalid &&
                   DecodeThumb(0xF000, 0, 0x1002).kind == ThumbInstruction::Invalid,
            "malformed and incomplete Thumb call pairs");

        Image image = LoadElf(g_thumb, 0x100000);
        const uint32_t entry = image.exports.at("thumb_roundtrip");
        Expect(image.Word(entry + 4) >> 24 == 0xFB && Writer::Known(0xFA000000) && Writer::Known(0xFBFFFFFF),
            "ARM BLX immediate includes the target halfword bit");
        image.functions.clear();
        image.functions[entry] = "entry";
        image.pointers.clear();
        image.sized.clear();
        image.guesses.clear();
        Translator translator(image);
        translator.Analyze();
        bool thumb = false;
        for (const auto& [address, function] : translator.Functions())
        {
            thumb |= function.thumb;
            translator.Translate(function);
        }
        Expect(thumb && translator.Problems().empty(), "ARM BLX discovers Thumb without symbols");

        // Bare odd constants in a program with Thumb code: a leaf that returns or branches to a known function is a
        // function, a loop is not.
        Image leaves;
        leaves.base = 0x1000;
        for (const uint32_t word : { 0xFA000000u, 0xE12FFF1Eu, 0x46C04770u, 0x47700008u, 0xE7FE0000u, 0xE7F70008u })
            for (int shift = 0; shift < 32; shift += 8)
                leaves.bytes.push_back(uint8_t(word >> shift));
        leaves.code = { { 0x1000, 0x1018 } };
        leaves.functions[0x1000] = "entry";
        leaves.guesses = { 0x100D, 0x1011, 0x1015 };
        Translator leafGuesses(leaves);
        leafGuesses.Analyze();
        Expect(leafGuesses.Functions().contains(0x100C) && leafGuesses.Functions().at(0x100C).thumb &&
                   !leafGuesses.Functions().contains(0x1010) && leafGuesses.Functions().contains(0x1014),
            "a guessed Thumb leaf or tail branch is a function, a guess that never returns is not");

        // A guessed Thumb function calling ARM code with "blx #imm" is no overlap.
        Image intoArm;
        intoArm.base = 0x1000;
        for (const uint32_t word : { 0xFA000000u, 0xE12FFF1Eu, 0x46C04770u, 0xF7FFB510u, 0xBD10EFF8u })
            for (int shift = 0; shift < 32; shift += 8)
                intoArm.bytes.push_back(uint8_t(word >> shift));
        intoArm.code = { { 0x1000, 0x1014 } };
        intoArm.functions[0x1000] = "entry";
        intoArm.guesses = { 0x100D };
        Translator armCalls(intoArm);
        armCalls.Analyze();
        Expect(armCalls.Functions().contains(0x100C) && armCalls.Functions().at(0x100C).thumb,
            "a guessed Thumb function that calls ARM code");

        // A Thumb function's pointer to another, made with "ldr r1, [pc, #4]; add r1, pc".
        Image madeInThumb;
        madeInThumb.base = 0x1000;
        for (const uint32_t word : { 0xFA000000u, 0xE12FFF1Eu, 0x44794901u, 0x46C04770u, 0x7u, 0x47700008u })
            for (int shift = 0; shift < 32; shift += 8)
                madeInThumb.bytes.push_back(uint8_t(word >> shift));
        madeInThumb.code = { { 0x1000, 0x1018 } };
        madeInThumb.functions[0x1000] = "entry";
        Translator thumbPointers(madeInThumb);
        thumbPointers.Analyze();
        Expect(thumbPointers.Functions().contains(0x1014) && thumbPointers.Functions().at(0x1014).thumb,
            "a Thumb pointer made with add rX, pc");

        // An ARM veneer to Thumb ("add r12, pc, #1; bx r12"); an odd address made for a string is no Thumb.
        Image veneer;
        veneer.base = 0x1000;
        for (const uint32_t word : { 0xE28FC001u, 0xE12FFF1Cu, 0x46C04770u, 0xE28F0001u, 0xE12FFF1Eu, 0x46C04770u })
            for (int shift = 0; shift < 32; shift += 8)
                veneer.bytes.push_back(uint8_t(word >> shift));
        veneer.code = { { 0x1000, 0x1018 } };
        veneer.functions[0x1000] = "veneer";
        veneer.functions[0x100C] = "string";
        Translator veneers(veneer);
        veneers.Analyze();
        Expect(veneers.Functions().contains(0x1008) && veneers.Functions().at(0x1008).thumb &&
                   !veneers.Functions().contains(0x1014),
            "a veneer's Thumb target is a function, an odd string address is not");

        // "add r0, pc, #0; bx lr" before a word that reads as code ("andeq r0, r0, r0"): a function in a console's
        // program, data in a library (what its startup code hands to the loader), read there by its loads alone.
        Image pointer;
        pointer.base = 0x1000;
        for (const uint32_t word : { 0xE28F0000u, 0xE12FFF1Eu, 0x00000000u, 0xE12FFF1Eu })
            for (int shift = 0; shift < 32; shift += 8)
                pointer.bytes.push_back(uint8_t(word >> shift));
        pointer.code = { { 0x1000, 0x1010 } };
        pointer.functions[0x1000] = "startup";
        for (const bool console : { false, true })
        {
            pointer.systemCalls = console;
            Translator pointers(pointer);
            pointers.Analyze();
            Expect(pointers.Functions().contains(0x1008) == console, "an address made from pc, in a library or not");
        }

        // "add pc, rA, rB" through a table of distances from the address "sub rA, pc, #n" made; two cases share one.
        Image added;
        added.base = 0x1000;
        for (const uint32_t word : { 0x1Cu, 0x24u, 0x1Cu, 0xE24F3014u, 0xE7932100u, 0xE082F003u, 0xFFFFFFFFu,
                 0xE3A00001u, 0xE12FFF1Eu, 0xE3A00002u, 0xE12FFF1Eu })
            for (int shift = 0; shift < 32; shift += 8)
                added.bytes.push_back(uint8_t(word >> shift));
        added.code = { { 0x100C, 0x102C } };
        added.functions[0x100C] = "switch";
        Translator switches(added);
        switches.Analyze();
        const auto& switching = switches.Functions().at(0x100C);
        const std::string text = switches.Translate(switching);
        Expect(switching.tables.contains(0x1014) &&
                   switching.tables.at(0x1014) == std::vector<uint32_t>({ 0x101C, 0x1024, 0x101C }) &&
                   text.find("case 0x1024u:") != std::string::npos &&
                   text.find("case 0x101Cu:") == text.rfind("case 0x101Cu:") && switches.Problems().empty(),
            "add pc, rA, rB through a table of distances, each case once");

        // ... and its index a multiple of 4 already, "ldr rB, [rA, rI]".
        Image bytes = added;
        bytes.bytes[0x10 + 1] = 0x20; // E7932000: ldr r2, [r3, r0]
        Translator offsets(bytes);
        offsets.Analyze();
        Expect(offsets.Functions().at(0x100C).tables.contains(0x1014), "a table of distances read with a byte index");

        // A loop of a console's program gives its kernel a chance to preempt at each turn; an Android library's not.
        Image loop;
        loop.base = 0x1000;
        for (const uint32_t word : { 0xE2500001u, 0x1AFFFFFDu, 0xE12FFF1Eu }) // subs r0, r0, #1; bne 1000; bx lr
            for (int shift = 0; shift < 32; shift += 8)
                loop.bytes.push_back(uint8_t(word >> shift));
        loop.code = { { 0x1000, 0x100C } };
        loop.functions[0x1000] = "loop";
        for (const bool console : { true, false })
        {
            loop.systemCalls = console;
            Translator turns(loop);
            turns.Analyze();
            Expect((turns.Translate(turns.Functions().at(0x1000)).find("ArmSystemCall(ctx, ArmYield)") !=
                       std::string::npos) == console,
                console ? "a console's loop checks for preemption" : "an Android loop does not");
        }

        // A console's calls keep their return addresses; a popped pc that is an outer frame's leaves the frames between.
        Image pops;
        pops.base = 0x1000;
        pops.systemCalls = true;
        for (const uint32_t word : { 0xE92D4010u, 0xEB000000u, 0xE8BD8010u, 0xE12FFF1Eu })
            for (int shift = 0; shift < 32; shift += 8)
                pops.bytes.push_back(uint8_t(word >> shift)); // push {r4, lr}; bl 100C; pop {r4, pc}; bx lr
        pops.code = { { 0x1000, 0x1010 } };
        pops.functions[0x1000] = "caller";
        Translator popping(pops);
        popping.Analyze();
        const std::string popper = popping.Translate(popping.Functions().at(0x1000));
        Expect(popper.find("arm::PushReturn(ctx); sub_0000100C(ctx, base); if (!arm::PopReturn(ctx)) return;") !=
                       std::string::npos &&
                   popper.find("if (arm::ReturnsTo(ctx, x))") != std::string::npos,
            "a console's call keeps its return address, a popped pc is checked against them");
        Image jumps = pops;
        const uint32_t viaRegister[] = { 0xE1A0600E, 0xE1A0F006 }; // 100C: mov r6, lr; mov pc, r6
        jumps.bytes.resize(0x1014);
        memcpy(jumps.bytes.data() + 0xC, viaRegister, sizeof viaRegister);
        jumps.code = { { 0x1000, 0x1014 } };
        Translator jumping(jumps);
        jumping.Analyze();
        Expect(
            jumping.Translate(jumping.Functions().at(0x100C)).find("if (arm::ReturnsTo(ctx, x))") != std::string::npos,
            "a console's jump through a register to a waiting frame's address returns");
        Image returns = pops;
        const uint32_t viaLr[] = { 0xE12FFF1E }; // 100C: bx lr
        memcpy(returns.bytes.data() + 0xC, viaLr, sizeof viaLr);
        Translator returning(returns);
        returning.Analyze();
        const std::string returner = returning.Translate(returning.Functions().at(0x100C));
        Expect(returner.find("if (arm::ReturnsTo(ctx, x))") != std::string::npos &&
                   returner.find("if (arm::Target(ctx, x) != ArmBadCall)") != std::string::npos,
            "a console's bx lr to an address no frame waits for jumps there");
        Expect(popper.find("x != entry") == std::string::npos,
            "a console's popped pc that is its own lr, set by hand before a jump, jumps there");
        Image android = pops;
        android.systemCalls = false;
        Translator androids(android);
        androids.Analyze();
        Expect(androids.Translate(androids.Functions().at(0x1000)).find("x != entry") != std::string::npos,
            "an Android function's popped pc that is its own lr returns");
        ArmContext frames{};
        frames.r[14] = 0x2000; // outer call, waiting at 2000
        arm::PushReturn(frames);
        frames.r[14] = 0x3000; // inner call, waiting at 3000
        arm::PushReturn(frames);
        const bool outer = arm::ReturnsTo(frames, 0x2000), inner = arm::PopReturn(frames), at = arm::PopReturn(frames);
        Expect(outer && !inner && at && frames.unwind == 0 && frames.depth == 0,
            "a return to the outer frame's address leaves the inner frame");

        // A console's callee may hand state back in r4-r12: "bl f; mov r0, r12" with f "mov r12, #5; bx lr".
        Image state;
        state.base = 0x1000;
        for (const uint32_t word : { 0xEB000001u, 0xE1A0000Cu, 0xE12FFF1Eu, 0xE3A0C005u, 0xE12FFF1Eu })
            for (int shift = 0; shift < 32; shift += 8)
                state.bytes.push_back(uint8_t(word >> shift));
        state.code = { { 0x1000, 0x1014 } };
        state.functions[0x1000] = "caller";
        for (const bool console : { true, false })
        {
            state.systemCalls = console;
            Translator handing(state);
            handing.Analyze();
            const std::string caller = handing.Translate(handing.Functions().at(0x1000));
            const std::string callee = handing.Translate(handing.Functions().at(0x100C));
            const size_t call = caller.find("sub_0000100C(ctx, base);");
            Expect((caller.find("r12 = ctx.r[12];", call) != std::string::npos &&
                       callee.find("ctx.r[12] = r12;") != std::string::npos) == console,
                console ? "a console's callee hands r12 back" : "an Android callee does not");
        }

        Image svc;
        svc.base = 0x1000;
        svc.bytes = { 0x32, 0xDF, 0x70, 0x47, 0xFF, 0xFF };
        svc.code = { { 0x1000, 0x1006 } };
        svc.functions[0x1001] = "svc";
        svc.systemCalls = true;
        Translator calls(svc);
        calls.Analyze();
        const auto& function = calls.Functions().at(0x1000);
        Expect(function.reached.size() == 2 &&
                   calls.Translate(function).find("ArmSystemCall(ctx, 0x32u)") != std::string::npos,
            "Thumb svc reaches the host and bx lr excludes following data");
        svc.bytes = { 0x00, 0xE0, 0xFF, 0xFF, 0x70, 0x47 };
        Translator pooled(svc);
        pooled.Analyze();
        const auto& branch = pooled.Functions().at(0x1000);
        pooled.Translate(branch);
        Expect(branch.reached == std::vector<uint32_t>({ 0x1000, 0x1004 }) && pooled.Problems().empty(),
            "Thumb unconditional branches skip literal data");
        for (const uint16_t jump : { uint16_t(0x4687), uint16_t(0x4487), uint16_t(0xBD00) })
        {
            svc.bytes = { uint8_t(jump), uint8_t(jump >> 8), 0xFF, 0xFF, 0xFF, 0xFF };
            Translator leaving(svc);
            leaving.Analyze();
            Expect(leaving.Functions().at(0x1000).reached.size() == 1,
                "Thumb pc writes and pop pc end the flow before data");
        }
    }

    void TestLibrary()
    {
        std::vector<armrecomp::Image> images;
        images.push_back(armrecomp::LoadElf(g_library, g_armLayout.imageBase));
        images.push_back(armrecomp::LoadElf(g_library2, armrecomp::BaseAfter(images[0]), images));
        images.push_back(armrecomp::LoadElf(g_library3, armrecomp::BaseAfter(images[1]), images));
        images.push_back(armrecomp::LoadElf(g_thumb, armrecomp::BaseAfter(images[2]), images));
        const armrecomp::Image &image = images[0], &second = images[1], &thumb = images[3];
        Expect(image.codeBase == g_armLayout.codeBase && images[3].end == g_armLayout.imageEnd &&
                   images[3].codeEnd == g_armLayout.codeBase + g_armLayout.codeSize,
            "the translated libraries are these");
        std::vector<uint8_t> guest(g_armLayout.imageEnd + 0x10000);
        for (const armrecomp::Image& loaded : images)
            memcpy(guest.data() + loaded.base, loaded.bytes.data(), loaded.bytes.size());

        g_armCodeBase = g_armLayout.codeBase;
        g_armCodeSize = g_armLayout.codeSize;
        std::vector<ArmFunc*> table(g_armLayout.codeSize / 2, ArmBadCall);
        g_armFuncTable = table.data();
        for (const ArmFuncMapping* f = g_armFunctions; f->host != nullptr; f++)
            table[((f->guest & ~1u) - g_armLayout.codeBase) / 2] = f->host;
        int values = 0;
        for (const ArmImport* i = g_armImports; i->name != nullptr; i++)
            if (i->data && strcmp(i->name, "host_value") == 0)
            {
                arm::Store<uint32_t>(guest.data(), i->guest, 500);
                values++;
            }
        Expect(values == 1, "the imported object is known, and one for both libraries");

        auto callIn = [&](const armrecomp::Image& in, const char* name, uint32_t a, uint32_t b = 0) {
            ArmContext ctx{};
            ctx.r[0] = a;
            ctx.r[1] = b;
            const uint32_t stack = uint32_t(guest.size()) - 16;
            ctx.r[13] = stack;
            if (setjmp(g_trap) != 0)
                return 0xDEADu;
            arm::Target(ctx, in.exports.at(name))(ctx, guest.data());
            return ctx.r[0];
        };
        auto call = [&](const char* name, uint32_t a, uint32_t b = 0) { return callIn(image, name, a, b); };
        Expect(callIn(thumb, "thumb_roundtrip", 5) == 25, "ARM BLX, Thumb BL and BLX, loop, literals and push/pop");
        const uint32_t leaf = thumb.Word(thumb.exports.at("thumb_address"));
        Expect(callIn(thumb, "thumb_pointer", 10, leaf) == 23, "an odd pointer calls Thumb at a halfword address");
        Expect(callIn(thumb, "thumb_flags", 0) == 11 && callIn(thumb, "thumb_flags", 1) == 22,
            "Thumb high-register mov and add preserve comparison flags");
        Expect((callIn(thumb, "thumb_pointer", 0, thumb.exports.at("thumb_link")) & 1) == 1,
            "Thumb register calls set the return-state bit in lr");
        Expect(callIn(thumb, "thumb_memory", 0x7F, 0x1000) == 0x7F00,
            "Thumb register and immediate transfers, signed loads, sp arithmetic and revsh");
        Expect(call("is_ready", 0) == 0, "nothing ran yet");
        for (const uint32_t* function = g_armInitializers; *function != 0; function++)
        {
            ArmContext ctx{};
            arm::Target(ctx, *function)(ctx, guest.data());
        }
        Expect(call("is_ready", 0) == 5, "the initializers");
        Expect(call("sum_to", 100) == 5050, "a loop");
        Expect(call("pick", 0) == 10 && call("pick", 1) == 20 && call("pick", 2) == 30 && call("pick", 3) == 10 &&
                   call("pick", 4) == 0xFFFFFFFF,
            "a switch");
        Expect(call("fibonacci", 20) == 6765, "recursion");
        Expect(call("tail", 1) == 2002, "a tail call and a literal");
        Expect(call("apply", 0, 21) == 42 && call("apply", 1, 10) == 55 && call("apply", 2, 0xF) == 0xF0,
            "a table of functions");
        Expect(call("local_pointer", 5) == 12, "a local function's address made from the GOT's");
        Expect(call("imported", 3, 4) == 507, "imports");
        Expect(call("floats", std::bit_cast<uint32_t>(1.25f)) == std::bit_cast<uint32_t>(2.5f), "d8 across a call");
        Expect(call("jumps", 100) == 142, "setjmp and longjmp");
        Expect(call("checked", 1) == 1 && call("checked", 0) == 0xDEAD, "a call that never returns");
        Expect(call("checked_unknown", 1) == 1 && call("checked_unknown", 0) == 0xDEAD && g_lastImport == "host_fail",
            "an unknown call that never returns");

        Expect(
            callIn(second, "across", 10) == (55 + 10 + 1000) * 2, "another library's functions, called and jumped to");
        Expect(callIn(second, "through_pointer", 4) == 510, "its function's address, and the object both import");
        Expect(callIn(second, "weak_symbols", 0) == 1, "a weak symbol it has, and one nothing has");
        Expect(callIn(second, "is_ready", 0) == 77 && call("is_ready", 0) == 5, "a name both export");
        callIn(second, "own_import", 1);
        Expect(g_lastImport == "host_double", "an import only the second has");
        Expect(second.functions.size() == 10, "a local Thumb function is left out, not its neighbours");
        Expect(callIn(second, "calls_unlisted", 4) == 7, "nor an ARM function the table does not have");
        Expect(callIn(second, "flush", 1) == 0 && callIn(second, "other_call", 1) == 0xDEAD, "system calls");

        ArmContext ctx{};
        const bool trapped = setjmp(g_trap) != 0;
        if (!trapped)
            arm::Target(ctx, image.exports.at("sum_to") + 2)(ctx, guest.data());
        Expect(trapped, "a call to no function");
    }

    // A constant may be a place in the code by chance, seen from the GOT: what is there must read as code.
    void TestGuessedFunctions()
    {
        constexpr uint32_t words[] = {
            0xE59F3004, // 1000: ldr r3, 100C
            0xE59F2004, // 1004: ldr r2, 1010
            0xE12FFF1E, // 1008: bx lr
            0x00001014, // 100C: not a function's address
            0x0000101C, // 1010: one
            0x00000000,
            0xFFFEFFFF, // 1014: constants, the second no instruction
            0xE3A00001, // 101C: mov r0, #1
            0xE12FFF1E, // 1020: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        for (const auto& [address, function] : translator.Functions())
            translator.Translate(function);
        Expect(translator.Functions().contains(0x101C), "a function only a constant leads to");
        Expect(!translator.Functions().contains(0x1014) && translator.Problems().empty(), "constants are not code");
    }

    // A 3DS program: .code at its extended header's addresses, svc to the host, a function only a vtable leads to.
    void TestCtrProgram()
    {
        constexpr uint32_t text[] = {
            0xE3A00005, // 100000: mov r0, #5
            0xEF000032, // 100004: svc 0x32
            0xE2800001, // 100008: add r0, r0, #1
            0xE12FFF1E, // 10000C: bx lr
            0xE3A00007, // 100010: mov r0, #7, only the read-only data points here
            0xE12FFF1E, // 100014: bx lr
            0xFFFEFFFF, // 100018: no instruction, though the data points here
            0xE12FFF1E,
            0xE3A00009, // 100020: mov r0, #9, a static constructor
            0xE12FFF1E, // 100024: bx lr
            0xFFFFFFF8, // 100028: the constructors' table, each word relative to itself: 100020
        };
        std::vector<uint8_t> code(0x2000 + 4);
        memcpy(code.data(), text, sizeof text);
        const uint32_t pointers[] = { 0x100010, 0x100018 };
        memcpy(code.data() + 0x1000, pointers, sizeof pointers);
        std::vector<uint8_t> header(0x400);
        const uint32_t segments[] = { 0x100000, 1, sizeof text, 0x10000, 0x101000, 1, 8, 0, 0x102000, 1, 4, 0x10 };
        memcpy(header.data() + 0x10, segments, sizeof segments); // text, stack, read-only, -, data, bss
        const armrecomp::Image image = armrecomp::LoadCtr(code, header);
        Expect(image.base == 0x100000 && image.end == 0x103000 && image.readOnlyEnd == 0x102000, "the layout");
        Expect(image.systemCalls && image.functions.contains(0x100000), "the entry, svc to the host");
        Expect(image.functions.contains(0x100020) && image.code.back().end == 0x100028, "the constructors' table");
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(0x100010), "a function only a pointer in the data leads to");
        Expect(!translator.Functions().contains(0x100018), "a pointer to what is no code");
        const std::string entry = translator.Translate(translator.Functions().at(0x100000));
        Expect(translator.Problems().empty(), "svc translated");
        const size_t svc = entry.find("ArmSystemCall(ctx, 0x32u); r0 = ctx.r[0];");
        Expect(svc != std::string::npos && entry.rfind("ctx.r[0] = r0;", svc) != std::string::npos,
            "the registers handed to the kernel and back");

        // The same table at the read-only data's end instead.
        std::vector<uint8_t> late = code;
        std::vector<uint8_t> lateHeader = header;
        const uint32_t lateSizes[] = { sizeof text - 4, 0x18 };
        memcpy(lateHeader.data() + 0x18, &lateSizes[0], 4);
        memcpy(lateHeader.data() + 0x28, &lateSizes[1], 4);
        for (uint32_t i = 0; i < 4; i++)
        {
            const uint32_t at = 0x101008 + i * 4, distance = (i % 2 == 0 ? 0x100020 : 0x100010) - at;
            memcpy(late.data() + (at - 0x100000), &distance, 4);
        }
        const armrecomp::Image lateImage = armrecomp::LoadCtr(late, lateHeader);
        Expect(lateImage.functions.contains(0x100020) && lateImage.functions.contains(0x100010) &&
                   lateImage.code.back().end == 0x100028,
            "the constructors' table at the read-only data's end");

        bool refused = false;
        try
        {
            armrecomp::LoadCtr(std::span(code).first(0x1000), header);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Expect(refused, ".code shorter than its segments");
        refused = false;
        header[0x21] = 0x20; // read-only data at 0x102000, a page past the text
        try
        {
            armrecomp::LoadCtr(code, header);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Expect(refused, "segments that do not follow each other");
    }

    // A function that only ends in one that never returns does not either: what follows a call to it is data.
    void TestNoReturn()
    {
        constexpr uint32_t words[] = {
            0xEB000002, // 1000: bl 1010
            0xE3A00001, // 1004: constants that read as code, then one that does not
            0xE12FFF1E,
            0xFFFEFFFF,
            0xE92D4010, // 1010: push {r4, lr}
            0x0A000001, // 1014: beq 1020
            0xEB000004, // 1018: bl 1030
            0xFFFEFFFF,
            0xEBFFFFFC, // 1020: bl 1018, the second half of the function before
            0xE12FFF1E, // 1024: bx lr, never reached
            0x00000000,
            0x00000000,
            0xEAFFFFFE, // 1030: b 1030
            0xE3500000, // 1034: cmp r0, #0
            0x012FFF1E, // 1038: bxeq lr, so this one returns
            0xEAFFFFFB, // 103C: b 1030
            0xEBFFFFFB, // 1040: bl 1034
            0xE12FFF1E, // 1044: bx lr
            0xE3A03000, // 1048: mov r3, #0
            0xE5832000, // 104C: str r2, [r3], which no process survives
            0xE12FFF1E, // 1050: bx lr
            0xEBFFFFFB, // 1054: bl 1048
            0xE3A00001,
            0xFFFEFFFF,
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" }, { 0x1034, "" }, { 0x1040, "" }, { 0x1048, "" }, { 0x1054, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        for (const auto& [address, function] : translator.Functions())
            translator.Translate(function);
        Expect(translator.Problems().empty(), "what follows a call that never returns is not read");
        Expect(translator.Functions().at(0x1000).reached.size() == 1, "nor kept");
        Expect(translator.Functions().at(0x1040).reached.size() == 2, "a function that may return does");
    }

    // A constant pool after a call that returns (a stub failure handler): its loader is more than 64 bytes before it.
    void TestPoolAfterCall()
    {
        std::vector<uint32_t> words{ 0xE59F1044 }; // 1000: ldr r1, [pc, #0x44], the word at 104C
        words.resize(18, 0xE1A00000); // nops
        words.insert(words.end(), {
                                      0xEB000004, // 1048: bl 1060, which returns
                                      0x00000000, // 104C: the pool: a word that reads as code, then one that does not
                                      0xFFFEFFFF,
                                      0x00000000,
                                      0x00000000,
                                      0x00000000,
                                      0xE3A00000, // 1060: mov r0, #0
                                      0xE12FFF1E, // 1064: bx lr
                                  });
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(words.size() * 4);
        memcpy(image.bytes.data(), words.data(), image.bytes.size());
        image.code = { { 0x1000, 0x1000 + uint32_t(image.bytes.size()) } };
        image.functions = { { 0x1000, "" }, { 0x1060, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        for (const auto& [address, function] : translator.Functions())
            translator.Translate(function);
        Expect(translator.Problems().empty(), "a pool loaded from far before, after a call, is not read as code");
    }

    // A function only an address made from pc leads to: the ARM compiler's this-adjusting thunks.
    void TestPointerFromPc()
    {
        constexpr uint32_t words[] = {
            0xE3500000, // 1000: cmp r0, #0
            0x1240001C, // 1004: subne r0, r0, #28
            0xE12FFF1E, // 1008: bx lr
            0xE24F1014, // 100C: sub r1, pc, #20, 1000
            0xE5801000, // 1010: str r1, [r0]
            0xE12FFF1E, // 1014: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x100C, "" } };
        image.systemCalls = true;
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(0x1000), "a function only sub rX, pc leads to");
    }

    // A slot that holds a function's address, read through a constant: "ldr r1, =slot; ldr r1, [r1]; blx r1".
    void TestFunctionSlot()
    {
        constexpr uint32_t words[] = {
            0xE59F1008, // 1000: ldr r1, [pc, #8], 1010
            0xE5911000, // 1004: ldr r1, [r1]
            0xE12FFF31, // 1008: blx r1
            0xE12FFF1E, // 100C: bx lr
            0x00001014, // 1010: the slot's address
            0x00001018, // 1014: the slot
            0xE3A00001, // 1018: mov r0, #1
            0xE12FFF1E, // 101C: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(0x1018), "a function only a slot read through a constant holds");
    }

    // A pointer too far for one "add rX, pc, #n", made in two: "add r4, pc, #a; add r4, r4, #b; mov pc, r4".
    void TestPointerInTwoSteps()
    {
        constexpr uint32_t words[] = {
            0xE28F4F40, // 1000: add r4, pc, #0x100, 1108
            0xE2844008, // 1004: add r4, r4, #8, 1110
            0xE1A0F004, // 1008: mov pc, r4
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(0x118);
        memcpy(image.bytes.data(), words, sizeof words);
        const uint32_t target[] = { 0xE3A00002, 0xE12FFF1E }; // 1110: mov r0, #2; bx lr
        memcpy(image.bytes.data() + 0x110, target, sizeof target);
        image.code = { { 0x1000, 0x1118 } };
        image.functions = { { 0x1000, "" } };
        image.systemCalls = true;
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(0x1110) && !translator.Functions().contains(0x1108),
            "a pointer to code made in two steps");
    }

    // "add lr, pc, #4; beq decode; bne other": what follows runs when decode returns, as a function of its own.
    void TestLinkSetByHand()
    {
        constexpr uint32_t words[] = {
            0xE3500000, // 1000: cmp r0, #0
            0xE28FE004, // 1004: add lr, pc, #4, 1010
            0x0A000002, // 1008: beq 1018
            0x1A000003, // 100C: bne 1020
            0xE3A00001, // 1010: mov r0, #1
            0xE12FFF1E, // 1014: bx lr
            0xE3A00002, // 1018: mov r0, #2
            0xE12FFF1E, // 101C: bx lr
            0xE3A00003, // 1020: mov r0, #3
            0xE12FFF1E, // 1024: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" } };
        image.systemCalls = true;
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(0x1010), "an lr set by hand starts a function");
        image.systemCalls = false;
        armrecomp::Translator android(image);
        android.Analyze();
        Expect(!android.Functions().contains(0x1010), "not in an Android library");
    }

    // "mov rY, #0; str rX, [rY]" is a crash the code wants, unless a branch lands on the store with rY set otherwise.
    void TestStoreToZero()
    {
        constexpr uint32_t words[] = {
            0xE3500000, // 1000: cmp r0, #0
            0x12803004, // 1004: addne r3, r0, #4
            0x1A000000, // 1008: bne 1010
            0xE3A03000, // 100C: mov r3, #0
            0xE5838000, // 1010: str r8, [r3]
            0xE12FFF1E, // 1014: bx lr
            0xE3A03000, // 1018: mov r3, #0
            0xE5838000, // 101C: str r8, [r3]
            0xE12FFF1E, // 1020: bx lr, never reached
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" }, { 0x1018, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().at(0x1000).reached.back() == 0x1014, "a store to 0 that a branch also lands on");
        Expect(translator.Functions().at(0x1018).reached.back() == 0x101C, "a store to 0 alone is a crash");
    }

    // The ARM compiler's floating-point helpers read a word placed after their call through lr, and return past it.
    void TestWordAfterCall()
    {
        constexpr uint32_t words[] = {
            0xEB000002, // 1000: bl 1010
            0x3EFFFFED, // 1004: the word the helper reads
            0xE2800001, // 1008: add r0, r0, #1
            0xE12FFF1E, // 100C: bx lr
            0xE49E4004, // 1010: ldr r4, [lr], #4
            0xE12FFF1E, // 1014: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" }, { 0x1010, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        const std::string caller = translator.Translate(translator.Functions().at(0x1000));
        const size_t call = caller.find("ctx.r[14] = 0x1004u; sub_00001010(ctx, base);");
        Expect(call != std::string::npos && caller.find("goto loc_1008;", call) != std::string::npos &&
                   caller.find("ArmTrap") == std::string::npos,
            "the call goes on past the word its callee reads");
    }

    // A branch into code that is also a function of its own (the ARM compiler's division enters its loop that way)
    // hands the flags on: the target may read them first.
    void TestFlagsAcrossJump()
    {
        constexpr uint32_t words[] = {
            0xE1500001, // 1000: cmp r0, r1
            0xEA000000, // 1004: b 100C
            0xE12FFF1E, // 1008: bx lr
            0x23A00001, // 100C: movcs r0, #1, what another function calls
            0xE12FFF1E, // 1010: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" }, { 0x100C, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        const std::string compare = translator.Translate(translator.Functions().at(0x1000));
        const size_t jump = compare.find("[[clang::musttail]] return sub_0000100C");
        Expect(jump != std::string::npos &&
                   compare.rfind("ctx.flags = arm::PackFlags(n, z, c, v);", jump) != std::string::npos,
            "the flags go out with the jump");
        const std::string target = translator.Translate(translator.Functions().at(0x100C));
        Expect(target.find("c = ctx.flags >> 1 & 1") != std::string::npos, "and come in with the function");
    }

    // Older compilers call through a pointer with "mov lr, pc" then a jump: the code after it runs on return.
    void TestLinkedJump()
    {
        constexpr uint32_t words[] = {
            0xE1A0E00F, // 1000: mov lr, pc
            0xE593F014, // 1004: ldr pc, [r3, #0x14]
            0xE3500000, // 1008: cmp r0, #0
            0x01A0E00F, // 100C: moveq lr, pc
            0x012FFF12, // 1010: bxeq r2
            0xE3A0E000, // 1014: mov lr, #0, not pc
            0xE1A0F001, // 1018: mov pc, r1: a jump still
            0xE12FFF1E, // 101C: bx lr, never reached
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        const armrecomp::Function& function = translator.Functions().at(0x1000);
        Expect(function.reached.size() == 7, "what follows a call through mov lr, pc is read");
        const std::string code = translator.Translate(function);
        auto count = [&](std::string_view what) {
            size_t found = 0;
            for (size_t at = code.find(what); at != std::string::npos; at = code.find(what, at + 1))
                found++;
            return found;
        };
        Expect(count("[[clang::musttail]] return arm::Target") == 1, "only the last jump leaves");
        Expect(count("ctx.r[14] = 0x1008u; arm::Target") == 1 && count("ctx.r[14] = 0x1014u; arm::Target") == 1,
            "the two others are calls");

        // "add lr, pc, #4": a call that returns past a word of data, as Mono calls through an interface.
        constexpr uint32_t past[] = {
            0xE28FE004, // 2000: add lr, pc, #4
            0xE511F048, // 2004: ldr pc, [r1, #-72]
            0x00000000, // 2008: data
            0xE2800001, // 200C: add r0, r0, #1
            0xE12FFF1E, // 2010: bx lr
        };
        armrecomp::Image other;
        other.base = 0x2000;
        other.bytes.resize(sizeof past);
        memcpy(other.bytes.data(), past, sizeof past);
        other.code = { { 0x2000, 0x2000 + sizeof past } };
        other.functions = { { 0x2000, "" } };
        armrecomp::Translator second(other);
        second.Analyze();
        const armrecomp::Function& skipping = second.Functions().at(0x2000);
        const std::string skipped = second.Translate(skipping);
        Expect(skipping.reached.size() == 4 && skipped.find("ctx.r[14] = 0x200Cu; arm::Target") != std::string::npos &&
                   skipped.find("goto loc_200C;") != std::string::npos,
            "a call that returns past data, through add lr, pc");

        // lr set one instruction before the jump: the ARM compiler's static constructors' loop.
        constexpr uint32_t apart[] = {
            0xE28FE004, // 3000: add lr, pc, #4
            0xE0800004, // 3004: add r0, r0, r4
            0xE1A0F000, // 3008: mov pc, r0
            0xE2800001, // 300C: add r0, r0, #1
            0xE12FFF1E, // 3010: bx lr
        };
        armrecomp::Image third;
        third.base = 0x3000;
        third.bytes.resize(sizeof apart);
        memcpy(third.bytes.data(), apart, sizeof apart);
        third.code = { { 0x3000, 0x3000 + sizeof apart } };
        third.functions = { { 0x3000, "" } };
        armrecomp::Translator thirdTranslator(third);
        thirdTranslator.Analyze();
        const std::string constructors = thirdTranslator.Translate(thirdTranslator.Functions().at(0x3000));
        Expect(constructors.find("ctx.r[14] = 0x300Cu; arm::Target") != std::string::npos &&
                   constructors.find("musttail]] return arm::Target") == std::string::npos,
            "a call whose lr is set one instruction before");

        // Several instructions apart, loads, stores and a push among them: the ARM compiler's printf and scanf read
        // each character.
        constexpr uint32_t further[] = {
            0xE28FE014, // 5000: add lr, pc, #20
            0xE92D00F8, // 5004: push {r3, r4, r5, r6, r7}
            0xE0280899, // 5008: mla r8, r9, r8, r0
            0xE5810018, // 500C: str r0, [r1, #0x18]
            0xE1A00005, // 5010: mov r0, r5
            0xE595100C, // 5014: ldr r1, [r5, #0xc]
            0xE1A0F001, // 5018: mov pc, r1
            0xE2800001, // 501C: add r0, r0, #1
            0xE12FFF1E, // 5020: bx lr
        };
        armrecomp::Image fifth;
        fifth.base = 0x5000;
        fifth.bytes.resize(sizeof further);
        memcpy(fifth.bytes.data(), further, sizeof further);
        fifth.code = { { 0x5000, 0x5000 + sizeof further } };
        fifth.functions = { { 0x5000, "" } };
        armrecomp::Translator fifthTranslator(fifth);
        fifthTranslator.Analyze();
        const std::string reader = fifthTranslator.Translate(fifthTranslator.Functions().at(0x5000));
        Expect(reader.find("ctx.r[14] = 0x501Cu; arm::Target") != std::string::npos &&
                   reader.find("musttail]] return arm::Target") == std::string::npos,
            "a call whose lr is set several instructions before");

        // The ARM compiler's switch: the cases' addresses, loaded by pc from the words after the default's branch.
        constexpr uint32_t loaded[] = {
            0xE3510002, // 4000: cmp r1, #2
            0x379FF101, // 4004: ldrlo pc, [pc, r1, lsl #2]
            0xEA000004, // 4008: b 4020
            0x00004014, // 400C: case 0
            0x0000401C, // 4010: case 1
            0xE3A00001, // 4014: mov r0, #1
            0xE12FFF1E, // 4018: bx lr
            0xE3A00002, // 401C: mov r0, #2
            0xE12FFF1E, // 4020: bx lr
        };
        armrecomp::Image fourth;
        fourth.base = 0x4000;
        fourth.bytes.resize(sizeof loaded);
        memcpy(fourth.bytes.data(), loaded, sizeof loaded);
        fourth.code = { { 0x4000, 0x4000 + sizeof loaded } };
        fourth.functions = { { 0x4000, "" } };
        armrecomp::Translator fourthTranslator(fourth);
        fourthTranslator.Analyze();
        const std::string cases = fourthTranslator.Translate(fourthTranslator.Functions().at(0x4000));
        Expect(fourthTranslator.Problems().empty() && cases.find("case 0x0u:") == std::string::npos &&
                   cases.find("goto loc_4014;") != std::string::npos &&
                   cases.find("goto loc_401C;") != std::string::npos &&
                   cases.find("goto loc_4020;") != std::string::npos,
            "a switch that loads its cases' addresses");

        // A VFP instruction between the compare and the jump: its bits 12-15 name s0, not r0.
        constexpr uint32_t vfp[] = { 0xE3500002, 0xEE600A82, 0x379FF100, 0xEA000004, 0x00006018, 0x00006020, 0xE3A00001,
            0xE12FFF1E, 0xE3A00002, 0xE12FFF1E };
        armrecomp::Image vfpSwitch;
        vfpSwitch.base = 0x6000;
        vfpSwitch.bytes.resize(sizeof vfp);
        memcpy(vfpSwitch.bytes.data(), vfp, sizeof vfp);
        vfpSwitch.code = { { 0x6000, 0x6000 + sizeof vfp } };
        vfpSwitch.functions = { { 0x6000, "" } };
        armrecomp::Translator vfpTranslator(vfpSwitch);
        vfpTranslator.Analyze();
        const std::string vfpCases = vfpTranslator.Translate(vfpTranslator.Functions().at(0x6000));
        Expect(vfpTranslator.Problems().empty() && vfpCases.find("goto loc_6018;") != std::string::npos &&
                   vfpCases.find("goto loc_6020;") != std::string::npos,
            "a switch whose compare is before a VFP instruction");

        // Its compare may come well before, other registers written between.
        std::vector<uint32_t> distant = { 0xE3520002 }; // 6000: cmp r2, #2
        for (int i = 0; i < 10; i++)
            distant.push_back(i == 5 ? 0xE88C0042 : 0xE5930000); // stm r12, {r1, r6}; ldr r0, [r3]
        const uint32_t jump = 0x6000 + uint32_t(distant.size()) * 4;
        distant.insert(distant.end(), { 0x379FF102, 0xEA000002, jump + 16, jump + 16, 0xE3A00001, 0xE12FFF1E });
        armrecomp::Image sixth;
        sixth.base = 0x6000;
        sixth.bytes.resize(distant.size() * 4);
        memcpy(sixth.bytes.data(), distant.data(), distant.size() * 4);
        sixth.code = { { 0x6000, 0x6000 + uint32_t(distant.size()) * 4 } };
        sixth.functions = { { 0x6000, "" } };
        armrecomp::Translator sixthTranslator(sixth);
        sixthTranslator.Analyze();
        const std::string far = sixthTranslator.Translate(sixthTranslator.Functions().at(0x6000));
        Expect(far.find(std::format("goto loc_{:X};", jump + 16)) != std::string::npos &&
                   far.find("arm::Target") == std::string::npos,
            "a switch whose compare is ten instructions before");
    }

    uint32_t Word(const std::vector<uint8_t>& bytes, size_t at)
    {
        uint32_t value;
        memcpy(&value, bytes.data() + at, 4);
        return value;
    }

    // A library may hold some Thumb code (a texture encoder, say) and constants in its code that loading changes.
    void TestMixedLibrary()
    {
        const uint32_t base = g_armLayout.imageBase;
        std::vector<uint8_t> bytes(std::begin(g_library), std::end(g_library));
        const armrecomp::Image plain = armrecomp::LoadElf(bytes, base);
        const uint32_t pick = plain.exports.at("pick"), isReady = plain.exports.at("is_ready");
        const uint32_t fibonacci = plain.exports.at("fibonacci"), tail = plain.exports.at("tail");
        int symbols = 0, relocations = 0;
        for (size_t at = 0; at + 12 <= bytes.size(); at += 4)
            if ((Word(bytes, at) == pick - base || Word(bytes, at) == tail - base) &&
                bytes[at + 8] == 0x12) // the symbol's value, size and kind
                bytes[at] |= 1, symbols++;
            else if (relocations == 0 && Word(bytes, at) > isReady - base && Word(bytes, at) < bytes.size() * 2 &&
                     Word(bytes, at + 4) == 23) // R_ARM_RELATIVE
            {
                const uint32_t where = isReady + 16 - base; // the constant after its code
                memcpy(bytes.data() + at, &where, 4);
                relocations++;
            }
        Expect(symbols == 2 && relocations == 1, "the library is changed");
        const armrecomp::Image image = armrecomp::LoadElf(bytes, base);
        Expect(plain.IsCode(pick) && !image.IsCode(pick) && !image.functions.contains(pick) &&
                   !image.functions.contains(pick | 1),
            "Thumb code that does not decode as ARMv6K Thumb is left out");
        Expect(image.IsCode(isReady), "the code around it is not");
        Expect(image.IsCode(tail - 4) && image.IsCode(fibonacci), "nor the code between two of them, from its start");
        Expect(image.Word(isReady + 16) == plain.Word(isReady + 16) + base, "a constant in the code is relocated");
    }

    // A library as an ahead-of-time compiler writes it: data among the code, by its static symbols.
    void TestCompiledLibrary()
    {
        const armrecomp::Image image = armrecomp::LoadElf(
            std::vector<uint8_t>(std::begin(g_library3), std::end(g_library3)), g_armLayout.imageBase);
        const uint32_t bytes = image.exports.at("from_bytes"), table = image.exports.at("offsets");
        const uint32_t trapped = image.exports.at("trapped");
        Expect(image.IsCode(bytes) && image.IsCode(bytes + 4), "a sized function written as bytes is code");
        Expect(!image.IsCode(table) && !image.IsCode(table + 8), "a table among the code is not");
        Expect(image.IsCode(trapped + 8) && !image.pointers.contains(table), "nor what a relocated pointer leads to");
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(bytes) && translator.Functions().contains(bytes + 8) &&
                   !translator.Functions().contains(table),
            "the functions, a static one nothing calls by name included");
        const uint32_t switched = image.exports.at("got_switch");
        Expect(translator.Functions().contains(switched) && !translator.Functions().contains(switched + 0x3C) &&
                   !translator.Functions().contains(switched + 0x48) &&
                   translator.Functions().at(switched).end == switched + 0x50,
            "a loaded switch's cases stay labels of its function, read whole past the subroutine inside it");
        const armrecomp::Function& function = translator.Functions().at(trapped);
        Expect(function.reached.size() == 3, "a trap word ends the flow, the constant after it is not read");
        char trap[48];
        snprintf(trap, sizeof trap, "ArmTrap(ctx, 0x%Xu)", trapped + 8);
        Expect(translator.Translate(function).find(trap) != std::string::npos, "the trap");
        for (const auto& [begin, f] : translator.Functions())
            translator.Translate(f);
        Expect(translator.Problems().empty(), "no unknown instruction");
    }

    // An assembler's object, laid out as a linker would: Mono's ahead-of-time output needs no linker of the system's.
    void TestObject()
    {
        const uint32_t base = g_armLayout.imageBase;
        const armrecomp::Image image =
            armrecomp::LoadElf(std::vector<uint8_t>(std::begin(g_object), std::end(g_object)), base);
        const uint32_t entry = image.exports.at("entry"), table = image.exports.at("table");
        const uint32_t zeroed = image.exports.at("zeroed");
        Expect(image.IsCode(entry) && !image.IsCode(table) && table >= image.readOnlyEnd, "code, then data after it");
        Expect(image.Word(table) == entry && image.Word(table + 4) == 7 && image.pointers.contains(entry),
            "an absolute word holds its symbol's address once loaded");
        const uint32_t call = image.Word(entry + 4), helper = entry + 12;
        Expect(entry + 12 + uint32_t(int32_t(call << 8) >> 6) == helper, "a call reaches its function");
        Expect(image.Word(helper + 12) == table - (helper + 4 + 8), "a relative word, the distance to its symbol");
        Expect(image.Contains(zeroed, 8) && image.Word(zeroed) == 0 && image.Word(zeroed + 4) == 0, "zeroed data");
        armrecomp::Translator translator(image);
        translator.Analyze();
        Expect(translator.Functions().contains(entry) && translator.Functions().contains(helper), "both functions");
        for (const auto& [begin, f] : translator.Functions())
            translator.Translate(f);
        Expect(translator.Problems().empty(), "no unknown instruction");
    }

    void TestBadLibraries()
    {
        auto refused = [](std::vector<uint8_t> bytes, uint32_t base = g_armLayout.imageBase) {
            try
            {
                armrecomp::LoadElf(bytes, base);
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
            return false;
        };
        const std::vector<uint8_t> whole(std::begin(g_library), std::end(g_library));
        Expect(!refused(whole), "the whole library");
        Expect(refused({}) && refused(whole, g_armLayout.imageBase + 4), "an empty file, an unaligned base");
        std::vector<uint8_t> x86 = whole;
        x86[18] = 3;
        Expect(refused(x86), "another processor's library");
        std::vector<uint8_t> hardFloat = whole;
        hardFloat[37] |= 4;
        Expect(refused(hardFloat), "a hard-float library");
        // Cut anywhere or with any byte changed: refused or loaded, never read out of bounds (the sanitizers watch).
        for (size_t size = 0; size < whole.size(); size += 7)
            Expect(refused({ whole.begin(), whole.begin() + ptrdiff_t(size) }), "a cut library");
        for (size_t at = 0; at < whole.size(); at++)
        {
            std::vector<uint8_t> changed = whole;
            changed[at] ^= 0x41;
            refused(changed);
        }
    }
}

extern "C" void ArmBadCall(ArmContext& __restrict, uint8_t*) { longjmp(g_trap, 1); }
extern "C" void ArmTrap(ArmContext&, uint32_t) { longjmp(g_trap, 1); }
extern "C" void ArmMissingImport(ArmContext&, const char* name) { g_lastImport = name; }
// The resume itself is the Android host's (ArkeyanAndroidGuestTest runs it); here a plain call.
extern "C" void ArmResumable(ArmContext& ctx, uint8_t* base, ArmFunc* body, uint32_t, uint32_t) { body(ctx, base); }
extern "C" void ArmResume(ArmContext& ctx, uint8_t* base, uint32_t target) { arm::Target(ctx, target)(ctx, base); }
extern "C" jmp_buf* ArmSetjmpBuffer(ArmContext& ctx, uint32_t)
{
    g_jumpContext = ctx;
    return &g_jump;
}
ARM_FUNC(imp_longjmp)
{
    const uint32_t value = ctx.r[1];
    ctx = g_jumpContext;
    longjmp(g_jump, int(value));
}
ARM_FUNC(imp_host_add) { ctx.r[0] += ctx.r[1]; }

int main()
{
    TestSamples();
    TestSwap();
    TestExclusiveLock();
    TestThumbDecoder();
    TestLibrary();
    TestGuessedFunctions();
    TestCtrProgram();
    TestFlagsAcrossJump();
    TestPointerFromPc();
    TestStoreToZero();
    TestFunctionSlot();
    TestPointerInTwoSteps();
    TestLinkSetByHand();
    TestWordAfterCall();
    TestNoReturn();
    TestPoolAfterCall();
    TestLinkedJump();
    TestCompiledLibrary();
    TestMixedLibrary();
    TestObject();
    TestBadLibraries();
    printf(g_failures == 0 ? "OK\n" : "%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
