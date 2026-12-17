// The code-generation level of the translator's tests (docs/tools/toolchain/xenonrecomp.md): the C++ the patched
// translator emits for chosen samples (xenonrecomp_sample.h, from sample_gen.cpp), each compared with its checked-in text
// codegen_expected/<sample>.txt. No game code.
// usage: ArkeyanXenonRecompCodegenTest [--update [<sample>...]]: rewrites the checked-in texts, or adds these samples'.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::string text(std::istreambuf_iterator<char>(in), {});
        std::erase(text, '\r'); // a checkout with CRLF line ends
        return text;
    }

    // The sample's translated body, from its PPC_FUNC_IMPL line to the closing brace; empty when it is not there.
    std::string Body(const std::string& header, const std::string& sample)
    {
        const size_t start = header.find("PPC_FUNC_IMPL(__imp__" + sample + ") {\n");
        if (start == std::string::npos)
            return {};
        const size_t end = header.find("\n}\n", start);
        return end == std::string::npos ? std::string() : header.substr(start, end + 3 - start);
    }

    std::vector<std::string> Lines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);)
            lines.push_back(line);
        return lines;
    }
} // namespace

int main(int argc, char** argv)
{
    const std::filesystem::path dir = ARKEYAN_CODEGEN_EXPECTED;
    const std::string header = ReadText(ARKEYAN_CODEGEN_SAMPLES);
    const bool update = argc > 1 && std::string(argv[1]) == "--update";
    std::set<std::string> samples(argv + (update ? 2 : 1), argv + argc);
    for (const auto& entry : std::filesystem::directory_iterator(dir))
        if (entry.path().extension() == ".txt")
            samples.insert(entry.path().stem().string());
    int checks = 0, failures = 0;
    for (const std::string& sample : samples)
    {
        ++checks;
        const std::string body = Body(header, sample);
        if (body.empty())
        {
            ++failures;
            fprintf(stderr, "FAIL %s: not in the translated samples\n", sample.c_str());
            continue;
        }
        const std::filesystem::path file = dir / (sample + ".txt");
        if (update)
        {
            std::ofstream(file, std::ios::binary) << body;
            continue;
        }
        const std::vector<std::string> expected = Lines(ReadText(file)), emitted = Lines(body);
        for (size_t i = 0; i < std::max(expected.size(), emitted.size()); ++i)
        {
            const char* want = i < expected.size() ? expected[i].c_str() : "(end)";
            const char* got = i < emitted.size() ? emitted[i].c_str() : "(end)";
            if (std::string(want) != got)
            {
                ++failures;
                fprintf(stderr, "FAIL %s line %zu: expected '%s', emitted '%s'\n", sample.c_str(), i + 1, want, got);
                break;
            }
        }
    }
    printf("codegen: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
