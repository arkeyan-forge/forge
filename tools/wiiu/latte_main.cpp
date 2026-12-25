// ArkeyanLatteRecomp: a Wii U game's shaders as the runtime's shader cache (runtime/gpu/shader_cache.h), the way
// XenosRecomp writes an Xbox 360 game's, with the same compilers and the same lines on stdout (Arkeyan-Builder reads
// them).
#include "latte_shaders.h"
#include "wiiu/latte/translate.h"
// XenosRecomp's own: the compilers and their arguments.
#include "pch.h"
#include "dxc_compiler.h"
#include "shader_cache_key.h"
#ifdef __APPLE__
#include "air_compiler.h"
#endif
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iterator>
#include <thread>

namespace
{
    namespace fs = std::filesystem;
    using Bytes = std::vector<uint8_t>;

    enum : uint32_t
    {
        StreamDxil = 1,
        StreamSpirv = 2,
        StreamAir = 4
    };
#ifdef __APPLE__
    constexpr uint32_t BuiltStreams = StreamDxil | StreamSpirv | StreamAir;
#else
    constexpr uint32_t BuiltStreams = StreamDxil | StreamSpirv;
#endif
    uint32_t g_streams = BuiltStreams;

    struct Shader
    {
        latte::FoundShader from;
        Bytes streams[3]; // DXIL, SPIR-V, AIR
        uint32_t specConstants = 0;
        std::string error; // left out of the cache
        std::string dxilError; // in the cache, without DXIL
    };

    Bytes ReadFile(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), {} };
    }

    bool WriteFile(const fs::path& path, const void* data, size_t size)
    {
        std::ofstream file(path, std::ios::binary);
        file.write(static_cast<const char*>(data), std::streamsize(size));
        return bool(file.flush());
    }

    void Append(Bytes& to, uint32_t value)
    {
        for (int i = 0; i < 4; i++)
            to.push_back(uint8_t(value >> 8 * i));
    }

    // Count, the parts' sizes, then the parts.
    void AppendParts(Bytes& to, const std::vector<Bytes>& parts)
    {
        Append(to, uint32_t(parts.size()));
        for (const Bytes& part : parts)
            Append(to, uint32_t(part.size()));
        for (const Bytes& part : parts)
            to.insert(to.end(), part.begin(), part.end());
    }

    Bytes Take(IDxcBlob* blob)
    {
        const auto data = static_cast<const uint8_t*>(blob->GetBufferPointer());
        Bytes bytes(data, data + blob->GetBufferSize());
        blob->Release();
        return bytes;
    }

    // The compiled shaders of earlier runs, by what they are compiled from: a file holds the streams' sizes, the
    // streams.
    class Cache
    {
    public:
        explicit Cache(fs::path folder) : m_folder(std::move(folder))
        {
            std::error_code error;
            fs::create_directories(m_folder, error);
            m_compilers = "ArkeyanLatteRecomp 1\n" + DxcCompiler::signature();
#ifdef __APPLE__
            m_compilers += AirCompiler::signature();
#endif
        }

        fs::path PathOf(const std::string& text, bool pixel, uint32_t stream) const
        {
            const uint64_t compilers = XXH3_64bits(m_compilers.data(), m_compilers.size());
            const uint64_t hash =
                XXH3_64bits_withSeed(text.data(), text.size(), compilers + stream * 2 + (pixel ? 1 : 0));
            return m_folder / fmt::format("{:016X}.{}", hash,
                                  stream == StreamDxil    ? "dxil"
                                  : stream == StreamSpirv ? "spirv"
                                                          : "air");
        }

        // Written under another name and renamed: an interrupted run leaves no half file.
        static void Store(const fs::path& path, const Bytes& bytes)
        {
            fs::path temporary = path;
            temporary += ".tmp";
            std::error_code error;
            if (WriteFile(temporary, bytes.data(), bytes.size()))
                fs::rename(temporary, path, error);
        }

    private:
        fs::path m_folder;
        std::string m_compilers;
    };

    Bytes CompileDxil(DxcCompiler& compiler, const std::string& text, bool pixel, uint32_t specConstants)
    {
        std::vector<Bytes> variants; // one for each combination of the constants, D3D12 having none
        for (uint32_t value = 0; value <= specConstants; value++)
        {
            if ((value & ~specConstants) != 0)
                continue;
            IDxcBlob* blob = compiler.compile(text, pixel, false, false, value);
            if (blob == nullptr)
                throw std::runtime_error(fmt::format("DXIL compilation failed (specialization constants {})", value));
            signDxil(variants.emplace_back(Take(blob)).data(), variants.back().size());
        }
        Bytes entry;
        Append(entry, 0); // flags: no shader gives a point size
        AppendParts(entry, variants);
        return entry;
    }

    Bytes CompileSpirv(DxcCompiler& compiler, const std::string& text, bool pixel)
    {
        std::vector<Bytes> forms; // constants at offsets, then through addresses (runtime/gpu/constant_offsets.h)
        for (const bool addresses : { false, true })
        {
            IDxcBlob* blob = compiler.compile(text, pixel, false, true, 0, addresses);
            if (blob == nullptr)
                throw std::runtime_error("SPIR-V compilation failed");
            const Bytes module = Take(blob);
            if (!smolv::Encode(module.data(), module.size(), forms.emplace_back(), smolv::kEncodeFlagStripDebugInfo))
                throw std::runtime_error("SPIR-V encoding failed");
        }
        Bytes entry;
        AppendParts(entry, forms);
        return entry;
    }

    latte::Translation Translate(const latte::FoundShader& shader)
    {
        return latte::Translate(
            shader.stage, latte::Decode(shader.program.data(), uint32_t(shader.program.size())), shader.registers);
    }

    void Recompile(Shader& shader, const std::string& common, const Cache& cache)
    {
        const bool pixel = shader.from.stage == latte::Stage::Pixel;
        const latte::Translation translation = Translate(shader.from);
        if (!translation.error.empty())
        {
            shader.error = translation.error;
            return;
        }
        shader.specConstants = translation.specConstants;
        const std::string text = common + translation.text;
        thread_local DxcCompiler compiler;
        for (uint32_t index = 0; index < 3; index++)
        {
            const uint32_t stream = 1u << index;
            if ((g_streams & stream) == 0)
                continue;
            const fs::path path = cache.PathOf(text, pixel, stream);
            Bytes& bytes = shader.streams[index];
            bytes = ReadFile(path);
            if (!bytes.empty())
                continue;
            try
            {
#ifdef __APPLE__
                if (stream == StreamAir)
                    bytes = AirCompiler::compile(text);
                else
#endif
                    bytes = stream == StreamDxil ? CompileDxil(compiler, text, pixel, shader.specConstants)
                                                 : CompileSpirv(compiler, text, pixel);
                Cache::Store(path, bytes);
            }
            catch (const std::exception& exception)
            {
                (stream == StreamDxil ? shader.dxilError : shader.error) = exception.what();
            }
        }
    }

    // One backend's shaders, compressed as the runtime reads them (XenosRecomp's settings), as C++.
    std::string Blob(const Bytes& data, const char* variable, const char* constant)
    {
        Bytes compressed(ZSTD_compressBound(data.size()));
        ZSTD_CCtx* context = ZSTD_createCCtx();
        ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, 12);
        ZSTD_CCtx_setParameter(context, ZSTD_c_enableLongDistanceMatching, 1);
        ZSTD_CCtx_setParameter(context, ZSTD_c_windowLog, 27);
        const size_t size = ZSTD_compress2(context, compressed.data(), compressed.size(), data.data(), data.size());
        ZSTD_freeCCtx(context);
        if (ZSTD_isError(size))
            throw std::runtime_error(
                fmt::format("compressing the {} cache failed: {}", constant, ZSTD_getErrorName(size)));
        std::string text = fmt::format("const uint8_t g_compressed{}Cache[] = {{", variable);
        text.reserve(size * 4 + 256);
        for (size_t i = 0; i < size; i++)
            text.append(std::to_string(compressed[i])).push_back(',');
        text += fmt::format(
            "}};\nconst size_t g_{0}CacheCompressedSize = {1};\nconst size_t g_{0}CacheDecompressedSize = {2};\n",
            constant, size, data.size());
        return text;
    }

    bool WriteCache(const fs::path& path, const std::map<uint64_t, Shader>& shaders)
    {
        std::string text = "#include \"shader_cache.h\"\nShaderCacheEntry g_shaderCacheEntries[] = {\n";
        Bytes all[3];
        size_t count = 0;
        for (const auto& [hash, shader] : shaders)
        {
            if (!shader.error.empty())
                continue;
            text += fmt::format("\t{{ 0x{:X}", hash);
            for (int i = 0; i < 3; i++)
            {
                text += fmt::format(", {}, {}", all[i].size(), shader.streams[i].size());
                all[i].insert(all[i].end(), shader.streams[i].begin(), shader.streams[i].end());
            }
            text += fmt::format(", {}, \"shaders/{}\" }},\n", shader.specConstants, shader.from.name);
            count++;
        }
        if (count == 0) // an array cannot be empty
            text += "\t{},\n";
        text += "};\n";
        auto dxil = std::async(std::launch::async, Blob, std::cref(all[0]), "Dxil", "dxil");
        auto spirv = std::async(std::launch::async, Blob, std::cref(all[1]), "Spirv", "spirv");
        text += "#if defined(_WIN32)\n" + dxil.get() + "#endif\n";
#ifdef __APPLE__
        text += Blob(all[2], "Air", "air");
#endif
        text += spirv.get() + fmt::format("const size_t g_shaderCacheEntryCount = {};\n", count);
        return WriteFile(path, text.data(), text.size());
    }

    bool ParseStreams(std::string_view list)
    {
        g_streams = 0;
        while (!list.empty())
        {
            const std::string_view name = list.substr(0, list.find(','));
            list.remove_prefix(std::min(list.size(), name.size() + 1));
            const uint32_t stream = name == "dxil"    ? StreamDxil
                                    : name == "spirv" ? StreamSpirv
                                    : name == "air"   ? StreamAir
                                                      : 0;
            if ((stream & BuiltStreams) == 0)
            {
                fmt::println("Unknown or unsupported stream: {}", name);
                return false;
            }
            g_streams |= stream;
        }
        return true;
    }

    int Run(int argc, char** argv)
    {
        const fs::path output = argv[argc - 4], commonPath = argv[argc - 3];
        if (!ParseStreams(argv[argc - 1]))
            return 1;
        const Bytes commonBytes = ReadFile(commonPath);
        if (commonBytes.empty())
        {
            fmt::println("Cannot read {}", commonPath.string());
            return 1;
        }
        const std::string common(commonBytes.begin(), commonBytes.end());
#ifdef __APPLE__
        AirCompiler::commonHeader = common;
#endif

        std::map<uint64_t, Shader> shaders; // by the program's hash: what the runtime looks for (gpu::FindXenosShader)
        bool complete = true;
        for (int i = 1; i < argc - 4; i++)
        {
            std::vector<latte::FoundShader> found;
            std::vector<std::string> errors;
            latte::FindShaders(argv[i], found, errors);
            size_t added = 0;
            for (latte::FoundShader& shader : found)
            {
                const auto [entry, fresh] =
                    shaders.try_emplace(XXH3_64bits(shader.program.data(), shader.program.size()));
                if (fresh)
                    entry->second.from = std::move(shader), added++;
                else if (entry->second.from.registers != shader.registers &&
                         Translate(entry->second.from).text != Translate(shader).text)
                    // shortcut: the first use wins, a hash that covers the registers if a game ever draws with both.
                    fmt::println("{}: the program of {}, linked differently: not translated", shader.name,
                        entry->second.from.name);
            }
            fmt::println("{}: {} shaders, {} new", fs::path(argv[i]).filename().string(), found.size(), added);
            for (const std::string& error : errors)
                fmt::println("Unread shader {}", error);
            complete &= errors.empty();
        }
        if (shaders.empty())
        {
            fmt::println("No shader found");
            return 1;
        }

        const Cache cache(argv[argc - 2]);
        std::vector<Shader*> queue;
        for (auto& [hash, shader] : shaders)
            queue.push_back(&shader);
        const char* limit = std::getenv("ARKEYAN_SHADER_THREADS"); // to leave the machine to others
        const uint32_t threadCount =
            std::max(limit != nullptr ? uint32_t(std::atoi(limit)) : std::thread::hardware_concurrency(), 1u);
        fmt::println("Recompiling shaders with {} threads", threadCount);
        std::atomic<size_t> next = 0, done = 0;
        std::vector<std::thread> threads;
        for (uint32_t i = 0; i < threadCount; i++)
            threads.emplace_back([&] {
                for (size_t at; (at = next++) < queue.size();)
                {
                    try
                    {
                        Recompile(*queue[at], common, cache);
                    }
                    catch (const std::exception& exception)
                    {
                        queue[at]->error = exception.what();
                    }
                    const size_t finished = ++done;
                    if (finished % 10 == 0 || finished == queue.size())
                    {
                        fmt::println("Progress {} {}", finished, queue.size());
                        fflush(stdout);
                    }
                }
            });
        for (std::thread& thread : threads)
            thread.join();

        size_t failed = 0, withoutDxil = 0;
        for (const auto& [hash, shader] : shaders)
            if (!shader.error.empty())
            {
                fmt::println("Skipped {:016X} ({}): {}", hash, shader.from.name, shader.error);
                failed++;
            }
            else if (!shader.dxilError.empty())
            {
                fmt::println("No DXIL for {:016X} ({}): {}", hash, shader.from.name, shader.dxilError);
                withoutDxil++;
            }
        fmt::println("{} of {} shaders translated", shaders.size() - failed, shaders.size());
        if (withoutDxil != 0)
            fmt::println("{} of them without DXIL", withoutDxil);
        fmt::println("Creating shader cache...");
        fflush(stdout);
        if (!WriteCache(output, shaders))
        {
            fmt::println("Cannot write {}", output.string());
            return 1;
        }
        // What could not be read is missing without a hash to name it: the builder must not take the cache for
        // complete.
        return complete ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    if (argc < 6)
    {
        printf("Usage: ArkeyanLatteRecomp <archive, .rpx or folder>... <shader_cache.cpp> <shader_common.h> <cache "
               "folder> "
               "<streams: dxil,spirv,air>\n");
        return 1;
    }
    try
    {
        return Run(argc, argv);
    }
    catch (const std::exception& exception)
    {
        fmt::println("{}", exception.what());
        return 1;
    }
}
