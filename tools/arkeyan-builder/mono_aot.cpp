#include "mono_aot.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace arkeyan_builder
{
    namespace
    {
        std::string_view Trim(std::string_view text)
        {
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
                text.remove_prefix(1);
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
                text.remove_suffix(1);
            return text;
        }

        bool NameCharacter(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

        // "name:" at the start of the line, nothing after it.
        std::string_view Label(std::string_view line)
        {
            if (line.size() < 2 || line.back() != ':')
                return {};
            const std::string_view name = line.substr(0, line.size() - 1);
            return std::all_of(name.begin(), name.end(), NameCharacter) ? name : std::string_view();
        }

        // The first word after a directive, up to a comma or a space: ".size name, . - name" gives "name".
        std::string_view Operand(std::string_view line, std::string_view directive)
        {
            line = Trim(line);
            if (!line.starts_with(directive) || line.size() == directive.size() ||
                !std::isspace(static_cast<unsigned char>(line[directive.size()])))
                return {};
            line = Trim(line.substr(directive.size()));
            return line.substr(0, std::min(line.find(','), line.find_first_of(" \t")));
        }

        bool Starts(std::string_view line, std::string_view directive)
        {
            line = Trim(line);
            return line.starts_with(directive) && (line.size() == directive.size() ||
                                                      std::isspace(static_cast<unsigned char>(line[directive.size()])));
        }

        std::vector<std::string_view> Lines(const std::string& text)
        {
            std::vector<std::string_view> lines;
            size_t start = 0;
            while (start < text.size())
            {
                size_t end = text.find('\n', start);
                if (end == std::string::npos)
                    end = text.size();
                std::string_view line(text.data() + start, end - start);
                if (!line.empty() && line.back() == '\r')
                    line.remove_suffix(1);
                lines.push_back(line);
                start = end + 1;
            }
            return lines;
        }

        std::vector<std::string> SplitStubTables(const std::vector<std::string_view>& lines)
        {
            std::set<std::string_view> sized, functions;
            for (const std::string_view line : lines)
            {
                if (const std::string_view name = Operand(line, ".size"); !name.empty())
                    sized.insert(name);
                if (Trim(line).ends_with(",#function"))
                    if (std::string_view name = Operand(line, ".type"); !name.empty())
                        functions.insert(name);
            }
            std::vector<std::string> out;
            out.reserve(lines.size());
            size_t i = 0;
            while (i < lines.size())
            {
                out.emplace_back(lines[i]);
                const std::string_view name = Label(lines[i]);
                if (name.empty() || !functions.contains(name) || sized.contains(name))
                {
                    i++;
                    continue;
                }
                struct Entry
                {
                    size_t start, word; // the entry's first line, and its data word's
                    std::vector<std::string_view> bytes;
                };
                std::vector<Entry> entries;
                size_t j = i + 1;
                while (j < lines.size())
                {
                    size_t k = j;
                    while (
                        k < lines.size() && (Trim(lines[k]).empty() || (entries.empty() && !Label(lines[k]).empty())))
                        k++;
                    const size_t first = k;
                    while (k < lines.size() && Starts(lines[k], ".byte"))
                        k++;
                    if (k == first || k >= lines.size() || !Starts(lines[k], ".long"))
                        break;
                    Entry entry{ j, k, {} };
                    for (size_t b = first; b < k; b++)
                        entry.bytes.push_back(Trim(lines[b]));
                    entries.push_back(std::move(entry));
                    j = k + 1;
                }
                const bool same = !entries.empty() && std::all_of(entries.begin(), entries.end(), [&](const Entry& e) {
                    return e.bytes == entries.front().bytes;
                });
                if (!same)
                {
                    i++;
                    continue;
                }
                for (size_t n = 0; n < entries.size(); n++)
                {
                    const std::string label = std::string(name) + "_e" + std::to_string(n);
                    out.push_back("\t.type " + label + ",#function");
                    out.push_back(label + ":");
                    for (size_t line = entries[n].start; line < entries[n].word; line++)
                        out.emplace_back(lines[line]);
                    out.push_back("\t.size " + label + ",.-" + label);
                    out.emplace_back(lines[entries[n].word]);
                }
                i = entries.back().word + 1;
            }
            return out;
        }

        std::string Flatten(const std::vector<std::string>& lines)
        {
            using Key = std::pair<std::string, int>;
            std::vector<std::string> order; // the sections, as they first appear
            std::map<Key, std::vector<const std::string*>> parts;
            Key current{ ".text", 0 };
            auto open = [&](Key key) {
                if (std::find(order.begin(), order.end(), key.first) == order.end())
                    order.push_back(key.first);
                current = std::move(key);
            };
            open(current);
            for (const std::string& line : lines)
            {
                const std::string_view text = Trim(line);
                if (std::string_view name = Operand(line, ".section"); !name.empty())
                {
                    if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
                        name = name.substr(1, name.size() - 2);
                    open({ std::string(name), 0 });
                    continue;
                }
                if (const std::string_view number = Operand(line, ".subsection"); !number.empty())
                {
                    open({ current.first, std::stoi(std::string(number)) });
                    continue;
                }
                bool section = false;
                for (const std::string_view kind : { ".text", ".data", ".bss" })
                    if (text == kind || Starts(text, kind))
                    {
                        const std::string_view rest = Trim(text.substr(kind.size()));
                        if (rest.empty() || std::all_of(rest.begin(), rest.end(),
                                                [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
                        {
                            open({ std::string(kind), rest.empty() ? 0 : std::stoi(std::string(rest)) });
                            section = true;
                        }
                    }
                if (!section)
                    parts[current].push_back(&line);
            }
            std::string out;
            for (const std::string& name : order)
            {
                out += name == ".text" || name == ".data" || name == ".bss" ? name : ".section \"" + name + "\"";
                out += '\n';
                for (auto it = parts.lower_bound({ name, -1 }); it != parts.end() && it->first.first == name; ++it)
                    for (const std::string* line : it->second)
                        out.append(*line).append("\n");
            }
            return out;
        }
    }

    std::string PrepareMonoAssembly(const std::string& text) { return Flatten(SplitStubTables(Lines(text))); }
}
