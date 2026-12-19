// Writes the header arm_translate_test.cpp runs: every sample of arm_samples.inc translated as a function of its own.
// ArkeyanArmRecompSampleGen <header> [words]: with `words`, the samples come from that file instead (each a count and
// its words, 32-bit little-endian), for a check against a processor on any number of instructions.
#include "arm_translate.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <vector>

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
    constexpr uint32_t Base = 0x00100000;
    // Around a sample: its flags come from r13 and go back to it, which no sample uses (vmsr fpscr, r13; vmrs
    // APSR_nzcv, fpscr, then mov r13, #0; orrmi r13, r13, #8; orreq #4; orrcs #2; orrvs #1).
    constexpr uint32_t Before[] = { 0xEEE1DA10, 0xEEF1FA10 };
    constexpr uint32_t After[] = { 0xE3A0D000, 0x438DD008, 0x038DD004, 0x238DD002, 0x638DD001 };
    constexpr uint32_t Return = 0xE12FFF1E; // bx lr
}

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    std::vector<std::vector<uint32_t>> samples;
    if (argc > 2)
    {
        std::ifstream file(argv[2], std::ios::binary);
        const std::vector<char> bytes{ std::istreambuf_iterator<char>(file), {} };
        std::vector<uint32_t> words(bytes.size() / 4);
        memcpy(words.data(), bytes.data(), words.size() * 4);
        for (size_t at = 0; at < words.size() && words[at] < words.size() - at; at += words[at] + 1)
            samples.emplace_back(words.begin() + ptrdiff_t(at) + 1, words.begin() + ptrdiff_t(at + 1 + words[at]));
    }
    else
        for (const Sample& sample : g_samples)
            samples.push_back(sample.words);

    armrecomp::Image image;
    image.base = Base;
    image.bytes.resize(4);
    memcpy(image.bytes.data(), &Return, 4);
    image.functions.emplace(Base, "");
    std::string table;
    for (const std::vector<uint32_t>& words : samples)
    {
        const uint32_t address = Base + uint32_t(image.bytes.size());
        image.functions.emplace(address, "");
        table += fmt::format("    __imp__{},\n", armrecomp::Translator::Name(address));
        std::vector<uint32_t> function(std::begin(Before), std::end(Before));
        function.insert(function.end(), words.begin(), words.end());
        function.insert(function.end(), std::begin(After), std::end(After));
        // Out with a jump to another function, which hands every register on; a return only does the results.
        const uint32_t from = address + uint32_t(function.size()) * 4;
        function.push_back(0xEA000000 | ((Base - from - 8) >> 2 & 0xFFFFFF));
        const auto* bytes = reinterpret_cast<const uint8_t*>(function.data());
        image.bytes.insert(image.bytes.end(), bytes, bytes + function.size() * 4);
    }
    image.readOnlyEnd = Base + uint32_t(image.bytes.size());
    image.code.push_back({ Base, image.readOnlyEnd });

    armrecomp::Translator translator(image);
    translator.Analyze();
    std::string code = "#include \"arm_context.h\"\n\n";
    for (const auto& [address, function] : translator.Functions())
        code += translator.Translate(function);
    for (const armrecomp::Problem& problem : translator.Problems())
        fmt::print(stderr, "error: {:08X}: {}\n", problem.word, problem.what);
    code += "ArmFunc* const g_sampleFunctions[] = {\n" + table + "};\n";
    std::ofstream file(argv[1], std::ios::binary);
    file << code;
    return file.flush() && translator.Problems().empty() ? 0 : 1;
}
