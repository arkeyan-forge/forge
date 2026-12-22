// android.content.SharedPreferences, where a game keeps its settings and Unity its PlayerPrefs: one file for each
// name, in the folder Android keeps them in, written at each commit.
#include "files.h"
#include "jni.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>

namespace
{
    namespace fs = std::filesystem;
    using android::VarArgs;
    namespace jni = android::jni;

    // A value with its type's letter: i int, l long, f float (its bits), b boolean, s string.
    struct Value
    {
        char type = 0;
        std::string text;
    };
    using Entries = std::map<std::string, Value>;
    std::mutex g_mutex;
    std::map<std::string, Entries> g_files; // by name, read once
    std::string g_folder; // the guest's

    fs::path PathOf(const std::string& name) { return android::HostPath((g_folder + "/" + name + ".txt").c_str()); }
    // A line is "<type> <key>\t<value>", tabs, new lines and backslashes escaped.
    std::string Escape(const std::string& text)
    {
        std::string out;
        for (const char c : text)
            out += c == '\\' ? "\\\\" : c == '\t' ? "\\t" : c == '\n' ? "\\n" : std::string(1, c);
        return out;
    }
    std::string Unescape(const std::string& text)
    {
        std::string out;
        for (size_t i = 0; i < text.size(); i++)
        {
            if (text[i] != '\\' || i + 1 == text.size())
            {
                out += text[i];
                continue;
            }
            const char c = text[++i];
            out += c == 't' ? '\t' : c == 'n' ? '\n' : c;
        }
        return out;
    }
    Entries& Load(const std::string& name) // with g_mutex held
    {
        auto [it, added] = g_files.try_emplace(name);
        if (!added)
            return it->second;
        std::ifstream file(PathOf(name), std::ios::binary);
        for (std::string line; std::getline(file, line);)
        {
            const size_t tab = line.find('\t');
            if (line.size() < 2 || line[1] != ' ' || tab == std::string::npos)
                continue;
            it->second[Unescape(line.substr(2, tab - 2))] = { line[0], Unescape(line.substr(tab + 1)) };
        }
        return it->second;
    }
    // Written aside then renamed: a game stopped while writing keeps the last whole file.
    void Save(const std::string& name, const Entries& entries)
    {
        const fs::path path = PathOf(name), aside = fs::path(path).concat(".new");
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        {
            std::ofstream file(aside, std::ios::binary | std::ios::trunc);
            for (const auto& [key, value] : entries)
                file << value.type << ' ' << Escape(key) << '\t' << Escape(value.text) << '\n';
            if (!file)
                return;
        }
        fs::rename(aside, path, error);
    }

    // The object a method is called on is a string, the file's name, for SharedPreferences and its Editor alike.
    template <typename Read>
    jni::Method Getter(char type, Read read)
    {
        return [type, read](uint32_t object, VarArgs& arguments) -> uint64_t {
            const std::string key = jni::StringOf(arguments.Word());
            std::lock_guard lock(g_mutex);
            const Entries& entries = Load(jni::StringOf(object));
            const auto it = entries.find(key);
            return read(it != entries.end() && it->second.type == type ? &it->second.text : nullptr, arguments);
        };
    }
    template <typename Write>
    jni::Method Putter(char type, Write write)
    {
        return [type, write](uint32_t object, VarArgs& arguments) -> uint64_t {
            const std::string key = jni::StringOf(arguments.Word());
            const std::string text = write(arguments);
            std::lock_guard lock(g_mutex);
            Load(jni::StringOf(object))[key] = { type, text };
            return object;
        };
    }
    uint64_t Number(const std::string* text, uint64_t otherwise)
    {
        return text != nullptr ? strtoull(text->c_str(), nullptr, 10) : otherwise;
    }
}

namespace android::jni
{
    void AnswerPreferences(const std::string& folder)
    {
        g_folder = folder;
        Answer("*.getSharedPreferences(Ljava/lang/String;I)Landroid/content/SharedPreferences;",
            [](uint32_t, VarArgs& arguments) -> uint64_t { return NewString(StringOf(arguments.Word())); });
        const std::string get = "android/content/SharedPreferences.", put = "android/content/SharedPreferences$Editor.";
        Answer(get + "getInt(Ljava/lang/String;I)I",
            Getter('i', [](const std::string* text, VarArgs& arguments) { return Number(text, arguments.Word()); }));
        Answer(get + "getLong(Ljava/lang/String;J)J",
            Getter('l', [](const std::string* text, VarArgs& arguments) { return Number(text, arguments.Pair()); }));
        Answer(get + "getFloat(Ljava/lang/String;F)F",
            Getter('f', [](const std::string* text, VarArgs& arguments) { return Number(text, arguments.Word()); }));
        Answer(get + "getBoolean(Ljava/lang/String;Z)Z",
            Getter('b', [](const std::string* text, VarArgs& arguments) { return Number(text, arguments.Word()); }));
        Answer(get + "getString(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
            Getter('s', [](const std::string* text, VarArgs& arguments) -> uint64_t {
                const uint32_t otherwise = arguments.Word();
                return text != nullptr ? NewString(*text) : otherwise;
            }));
        Answer(get + "contains(Ljava/lang/String;)Z", [](uint32_t object, VarArgs& arguments) -> uint64_t {
            const std::string key = StringOf(arguments.Word());
            std::lock_guard lock(g_mutex);
            return Load(StringOf(object)).contains(key) ? 1 : 0;
        });
        Answer(get + "edit()Landroid/content/SharedPreferences$Editor;",
            [](uint32_t object, VarArgs&) -> uint64_t { return object; });

        auto word = [](VarArgs& arguments) { return std::to_string(arguments.Word()); };
        Answer(put + "putInt(Ljava/lang/String;I)Landroid/content/SharedPreferences$Editor;", Putter('i', word));
        Answer(put + "putFloat(Ljava/lang/String;F)Landroid/content/SharedPreferences$Editor;", Putter('f', word));
        Answer(put + "putBoolean(Ljava/lang/String;Z)Landroid/content/SharedPreferences$Editor;", Putter('b', word));
        Answer(put + "putLong(Ljava/lang/String;J)Landroid/content/SharedPreferences$Editor;",
            Putter('l', [](VarArgs& arguments) { return std::to_string(arguments.Pair()); }));
        Answer(put + "putString(Ljava/lang/String;Ljava/lang/String;)Landroid/content/SharedPreferences$Editor;",
            Putter('s', [](VarArgs& arguments) { return StringOf(arguments.Word()); }));
        Answer(put + "remove(Ljava/lang/String;)Landroid/content/SharedPreferences$Editor;",
            [](uint32_t object, VarArgs& arguments) -> uint64_t {
                const std::string key = StringOf(arguments.Word());
                std::lock_guard lock(g_mutex);
                Load(StringOf(object)).erase(key);
                return object;
            });
        Answer(put + "clear()Landroid/content/SharedPreferences$Editor;", [](uint32_t object, VarArgs&) -> uint64_t {
            std::lock_guard lock(g_mutex);
            Load(StringOf(object)).clear();
            return object;
        });
        // Changes are kept at once rather than at commit: what a game reads back before committing is the same.
        const Method commit = [](uint32_t object, VarArgs&) -> uint64_t {
            const std::string name = StringOf(object);
            std::lock_guard lock(g_mutex);
            Save(name, Load(name));
            return 1;
        };
        Answer(put + "commit()Z", commit);
        Answer(put + "apply()V", commit);
    }

    void ForgetPreferences()
    {
        std::lock_guard lock(g_mutex);
        g_files.clear();
    }
}
