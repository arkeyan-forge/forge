#pragma once

// Several of the game's shaders as the Metal text of one library: the system then reads shader_common.h, nearly all of a
// compile, once for the group. Each shader stands in a namespace of its own, and its macros end with it.
#include <cctype>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

namespace gpu::shadergroup
{
    struct Shader
    {
        uint64_t hash;
        std::string_view text; // after shader_common.h's
    };

    inline std::string Namespace(uint64_t hash)
    {
        char name[24];
        snprintf(name, sizeof(name), "s%016" PRIX64, hash);
        return name;
    }

    // Every macro `text` defines, in any branch of its conditions.
    inline std::string Undefine(std::string_view text)
    {
        constexpr std::string_view Define = "#define ";
        std::string out;
        for (size_t at = text.find(Define); at != std::string_view::npos; at = text.find(Define, at))
        {
            at += Define.size();
            size_t end = at;
            while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_'))
                end++;
            out.append("#undef ").append(text.substr(at, end - at)).push_back('\n');
        }
        return out;
    }

    inline std::string Join(std::string_view common, std::span<const Shader> shaders)
    {
        std::string out = "#ifndef __air__\n#define __air__ 1\n#endif\n"; // the texts' Metal branch
        out += common;
        for (const Shader& shader : shaders)
        {
            out += "\nnamespace " + Namespace(shader.hash) + "\n{\n";
            out += shader.text;
            out += "\n}\n" + Undefine(shader.text);
        }
        return out;
    }
}
