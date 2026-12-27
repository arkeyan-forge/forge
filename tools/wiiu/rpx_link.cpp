// ArkeyanRpxLink <file.rpx> <hooks.txt> <out dir>: links a Wii U executable and writes what its translation needs, in
// <out dir>: linked.elf, recomp.toml, switches.toml (XenonRecomp's) and ppc_wiiu_glue.cpp (compiled with its output).
#include "wiiu/loader/link.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace
{
    bool ReadFile(const char* path, std::vector<uint8_t>& out)
    {
        std::ifstream file(path, std::ios::binary);
        out.assign(std::istreambuf_iterator<char>(file), {});
        return file.good() || file.eof();
    }

    bool WriteFile(const std::filesystem::path& path, const void* data, size_t size)
    {
        std::ofstream file(path, std::ios::binary);
        file.write(static_cast<const char*>(data), std::streamsize(size));
        file.close();
        return !file.fail();
    }
}

int main(int argc, char** argv)
{
    if (argc != 4)
    {
        fprintf(stderr, "usage: ArkeyanRpxLink <file.rpx> <hooks.txt> <out dir>\n");
        return 2;
    }
    std::vector<uint8_t> executable, hooks;
    if (!ReadFile(argv[1], executable) || executable.empty() || !ReadFile(argv[2], hooks))
    {
        fprintf(stderr, "cannot read %s or %s\n", argv[1], argv[2]);
        return 1;
    }
    wiiu::loader::Rpx rpx;
    wiiu::loader::Image image;
    wiiu::loader::Translation translation;
    std::string error;
    if (!wiiu::loader::ReadRpx(executable.data(), executable.size(), rpx, error) ||
        !wiiu::loader::Link(rpx, image, error) ||
        !wiiu::loader::Translate(
            rpx, image, { reinterpret_cast<const char*>(hooks.data()), hooks.size() }, translation, error))
    {
        fprintf(stderr, "%s: %s\n", argv[1], error.c_str());
        return 1;
    }
    for (const std::string& message : translation.messages)
        printf("%s\n", message.c_str());
    const std::filesystem::path folder = argv[3];
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    bool written = WriteFile(folder / "linked.elf", translation.elf.data(), translation.elf.size());
    for (const auto& [name, text] : translation.files)
        written = WriteFile(folder / name, text.data(), text.size()) && written;
    if (!written)
        fprintf(stderr, "cannot write into %s\n", argv[3]);
    return written ? 0 : 1;
}
