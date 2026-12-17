// Without libFuzzer (ARKEYAN_FUZZ off: every ordinary build, AppleClang and MSVC included): runs each file of the
// folders and files given through the fuzz target once, so every corpus input stays a regression test.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    std::vector<fs::path> inputs;
    for (int i = 1; i < argc; ++i)
    {
        if (fs::is_directory(argv[i]))
        {
            for (const auto& entry : fs::directory_iterator(argv[i]))
                if (entry.is_regular_file())
                    inputs.push_back(entry.path());
        }
        else
            inputs.emplace_back(argv[i]);
    }
    if (inputs.empty())
    {
        fprintf(stderr, "usage: %s <corpus folder or input>...: no input found\n", argv[0]);
        return 1;
    }
    std::sort(inputs.begin(), inputs.end());
    for (const fs::path& input : inputs)
    {
        std::ifstream file(input, std::ios::binary);
        if (!file)
        {
            fprintf(stderr, "cannot read %s\n", input.string().c_str());
            return 1;
        }
        const std::vector<uint8_t> bytes{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        LLVMFuzzerTestOneInput(bytes.data(), bytes.size());
    }
    printf("%zu input(s) replayed\n", inputs.size());
    return 0;
}
