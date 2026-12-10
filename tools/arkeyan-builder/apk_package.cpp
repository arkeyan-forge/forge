#include "apk_package.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <stdexcept>
#include <system_error>

namespace apk
{
    namespace fs = std::filesystem;

    XmlAttribute XmlAttribute::String(std::string name, uint32_t id, std::string text)
    {
        XmlAttribute a;
        a.name = std::move(name);
        a.resourceId = id;
        a.text = std::move(text);
        return a;
    }

    XmlAttribute XmlAttribute::Int(std::string name, uint32_t id, uint32_t value, Type type)
    {
        XmlAttribute a;
        a.name = std::move(name);
        a.resourceId = id;
        a.type = type;
        a.value = value;
        return a;
    }

    XmlAttribute XmlAttribute::Bool(std::string name, uint32_t id, bool value)
    {
        return Int(std::move(name), id, value ? 0xffffffffu : 0u, Type::Boolean);
    }

    namespace
    {
        constexpr uint32_t NoIndex = 0xffffffffu;
        const char* const AndroidUri = "http://schemas.android.com/apk/res/android";

        void Put16(Bytes& out, uint32_t value)
        {
            out.push_back(uint8_t(value));
            out.push_back(uint8_t(value >> 8));
        }

        void Put32(Bytes& out, uint32_t value)
        {
            for (int i = 0; i < 4; i++)
                out.push_back(uint8_t(value >> (8 * i)));
        }

        void Put64(Bytes& out, uint64_t value)
        {
            for (int i = 0; i < 8; i++)
                out.push_back(uint8_t(value >> (8 * i)));
        }

        void Append(Bytes& out, const Bytes& more) { out.insert(out.end(), more.begin(), more.end()); }

        // A uint32 length, then the bytes.
        Bytes Prefixed(const Bytes& content)
        {
            Bytes out;
            Put32(out, uint32_t(content.size()));
            Append(out, content);
            return out;
        }

        Bytes PrefixedSequence(const std::vector<Bytes>& items)
        {
            Bytes all;
            for (const Bytes& item : items)
                Append(all, Prefixed(item));
            return Prefixed(all);
        }

        std::u16string Utf16(const std::string& text)
        {
            std::u16string out;
            for (size_t i = 0; i < text.size();)
            {
                uint8_t c = uint8_t(text[i]);
                uint32_t cp = c;
                int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
                if (extra != 0)
                    cp = c & (0x3f >> extra);
                for (int k = 1; k <= extra && i + size_t(k) < text.size(); k++)
                    cp = cp << 6 | (uint8_t(text[i + size_t(k)]) & 0x3f);
                i += size_t(extra) + 1;
                if (cp >= 0x10000)
                {
                    cp -= 0x10000;
                    out += char16_t(0xd800 + (cp >> 10));
                    out += char16_t(0xdc00 + (cp & 0x3ff));
                }
                else
                    out += char16_t(cp);
            }
            return out;
        }

        // The document's strings: attribute names with a resource id first, in the order of the resource map.
        struct StringPool
        {
            std::vector<std::string> strings;
            std::map<std::string, uint32_t> index;
            std::vector<uint32_t> resourceIds;

            uint32_t Add(const std::string& text)
            {
                auto found = index.find(text);
                if (found != index.end())
                    return found->second;
                strings.push_back(text);
                return index[text] = uint32_t(strings.size() - 1);
            }

            Bytes Chunk() const
            {
                Bytes data;
                std::vector<uint32_t> offsets;
                for (const std::string& text : strings)
                {
                    offsets.push_back(uint32_t(data.size()));
                    std::u16string units = Utf16(text);
                    if (units.size() >= 0x8000)
                        throw std::runtime_error("a manifest string is too long");
                    Put16(data, uint32_t(units.size()));
                    for (char16_t unit : units)
                        Put16(data, unit);
                    Put16(data, 0);
                }
                while (data.size() % 4 != 0)
                    data.push_back(0);
                Bytes chunk;
                const uint32_t header = 28;
                Put16(chunk, 0x0001);
                Put16(chunk, header);
                Put32(chunk, uint32_t(header + 4 * offsets.size() + data.size()));
                Put32(chunk, uint32_t(strings.size()));
                Put32(chunk, 0); // styles
                Put32(chunk, 0); // flags: UTF-16, unsorted
                Put32(chunk, uint32_t(header + 4 * offsets.size()));
                Put32(chunk, 0);
                for (uint32_t offset : offsets)
                    Put32(chunk, offset);
                Append(chunk, data);
                return chunk;
            }
        };

        void CollectAttributeNames(const XmlElement& element, std::map<uint32_t, std::string>& named)
        {
            for (const XmlAttribute& a : element.attributes)
                if (a.resourceId != 0)
                {
                    auto [it, added] = named.emplace(a.resourceId, a.name);
                    if (!added && it->second != a.name)
                        throw std::runtime_error("one resource id for two attribute names: " + a.name);
                }
            for (const XmlElement& child : element.children)
                CollectAttributeNames(child, named);
        }

        void CollectStrings(const XmlElement& element, StringPool& pool)
        {
            pool.Add(element.name);
            for (const XmlAttribute& a : element.attributes)
            {
                pool.Add(a.name);
                if (a.type == XmlAttribute::Type::String)
                    pool.Add(a.text);
            }
            for (const XmlElement& child : element.children)
                CollectStrings(child, pool);
        }

        void NodeHeader(Bytes& out, uint16_t type, uint32_t size, uint32_t line)
        {
            Put16(out, type);
            Put16(out, 16);
            Put32(out, size);
            Put32(out, line);
            Put32(out, NoIndex); // comment
        }

        void WriteElement(const XmlElement& element, StringPool& pool, uint32_t uri, uint32_t& line, Bytes& out)
        {
            // Sorted by resource id, those without one last: the framework looks attributes up in that order.
            std::vector<XmlAttribute> attributes = element.attributes;
            std::stable_sort(attributes.begin(), attributes.end(), [](const XmlAttribute& a, const XmlAttribute& b) {
                if ((a.resourceId == 0) != (b.resourceId == 0))
                    return b.resourceId == 0;
                return a.resourceId < b.resourceId;
            });
            NodeHeader(out, 0x0102, uint32_t(16 + 20 + 20 * attributes.size()), line++);
            Put32(out, NoIndex);
            Put32(out, pool.Add(element.name));
            Put16(out, 20); // attributeStart
            Put16(out, 20); // attributeSize
            Put16(out, uint32_t(attributes.size()));
            Put16(out, 0); // idIndex
            Put16(out, 0); // classIndex
            Put16(out, 0); // styleIndex
            for (const XmlAttribute& a : attributes)
            {
                bool text = a.type == XmlAttribute::Type::String;
                Put32(out, a.android ? uri : NoIndex);
                Put32(out, pool.Add(a.name));
                Put32(out, text ? pool.Add(a.text) : NoIndex);
                Put16(out, 8);
                out.push_back(0);
                out.push_back(uint8_t(a.type));
                Put32(out, text ? pool.Add(a.text) : a.value);
            }
            for (const XmlElement& child : element.children)
                WriteElement(child, pool, uri, line, out);
            NodeHeader(out, 0x0103, 24, line++);
            Put32(out, NoIndex);
            Put32(out, pool.Add(element.name));
        }

        uint32_t Crc32(uint32_t crc, const uint8_t* data, size_t size)
        {
            static const std::array<uint32_t, 256> table = [] {
                std::array<uint32_t, 256> t{};
                for (uint32_t i = 0; i < 256; i++)
                {
                    uint32_t c = i;
                    for (int k = 0; k < 8; k++)
                        c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
                    t[i] = c;
                }
                return t;
            }();
            crc = ~crc;
            for (size_t i = 0; i < size; i++)
                crc = table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
            return ~crc;
        }

        constexpr size_t ChunkSize = 1 << 20;

        // The v2/v3 content digest: SHA-256 of each 1 MB chunk of each section, then of the chunks' digests.
        struct ContentDigest
        {
            std::vector<Sha256Digest> chunks;

            void AddSection(const uint8_t* data, size_t size)
            {
                for (size_t at = 0; at < size; at += ChunkSize)
                    AddChunk(data + at, std::min(ChunkSize, size - at));
            }

            void AddChunk(const uint8_t* data, size_t size)
            {
                Bytes prefix{ 0xa5 };
                Put32(prefix, uint32_t(size));
                Sha256Hasher hasher;
                hasher.Update(prefix.data(), prefix.size());
                hasher.Update(data, size);
                chunks.push_back(hasher.Finish());
            }

            Bytes Finish() const
            {
                Bytes prefix{ 0x5a };
                Put32(prefix, uint32_t(chunks.size()));
                Sha256Hasher hasher;
                hasher.Update(prefix.data(), prefix.size());
                for (const Sha256Digest& chunk : chunks)
                    hasher.Update(chunk.data(), chunk.size());
                Sha256Digest top = hasher.Finish();
                return Bytes(top.begin(), top.end());
            }
        };

        // One signer of the v2 (sdkRange false) or v3 block.
        Bytes Signer(const SigningKey& key, const Bytes& digest, bool v3, uint32_t minSdk)
        {
            const uint32_t maxSdk = 0x7fffffff;
            Bytes algorithmDigest;
            Put32(algorithmDigest, EcdsaSha256);
            Append(algorithmDigest, Prefixed(digest));
            std::vector<Bytes> attributes;
            if (!v3)
            {
                // Stripping protection: a v2 verifier on a system that knows v3 then requires the v3 block.
                Bytes stripping;
                Put32(stripping, 0xbeeff00d);
                Put32(stripping, 3);
                attributes.push_back(stripping);
            }
            Bytes signedData = PrefixedSequence({ algorithmDigest });
            Append(signedData, PrefixedSequence({ key.certificate }));
            if (v3)
            {
                Put32(signedData, minSdk);
                Put32(signedData, maxSdk);
            }
            Append(signedData, PrefixedSequence(attributes));

            Bytes signature;
            Put32(signature, EcdsaSha256);
            Append(signature,
                Prefixed(SignatureDer(P256Sign(key.privateKey, Sha256Raw(signedData.data(), signedData.size())))));
            Bytes signer = Prefixed(signedData);
            if (v3)
            {
                Put32(signer, minSdk);
                Put32(signer, maxSdk);
            }
            Append(signer, PrefixedSequence({ signature }));
            Append(signer, Prefixed(PublicKeyDer(key.publicKey)));
            return signer;
        }

        Bytes SigningBlock(const SigningKey& key, const Bytes& digest, uint32_t minSdk)
        {
            Bytes pairs;
            for (bool v3 : { false, true })
            {
                Bytes value = PrefixedSequence({ Signer(key, digest, v3, minSdk) });
                Put64(pairs, value.size() + 4);
                Put32(pairs, v3 ? V3BlockId : V2BlockId);
                Append(pairs, value);
            }
            const char magic[] = "APK Sig Block 42";
            uint64_t size = pairs.size() + 8 + 16;
            Bytes block;
            Put64(block, size);
            Append(block, pairs);
            Put64(block, size);
            block.insert(block.end(), magic, magic + 16);
            return block;
        }

        void Write(std::ostream& out, const Bytes& bytes)
        {
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        }
    }

    Bytes BinaryXml(const XmlElement& root)
    {
        StringPool pool;
        std::map<uint32_t, std::string> named;
        CollectAttributeNames(root, named);
        for (const auto& [id, name] : named)
        {
            if (pool.index.count(name))
                throw std::runtime_error("one attribute name for two resource ids: " + name);
            pool.Add(name);
            pool.resourceIds.push_back(id);
        }
        uint32_t prefix = pool.Add("android");
        uint32_t uri = pool.Add(AndroidUri);
        CollectStrings(root, pool);

        Bytes body;
        uint32_t line = 1;
        NodeHeader(body, 0x0100, 24, line);
        Put32(body, prefix);
        Put32(body, uri);
        WriteElement(root, pool, uri, line, body);
        NodeHeader(body, 0x0101, 24, line);
        Put32(body, prefix);
        Put32(body, uri);

        Bytes map;
        Put16(map, 0x0180);
        Put16(map, 8);
        Put32(map, uint32_t(8 + 4 * pool.resourceIds.size()));
        for (uint32_t id : pool.resourceIds)
            Put32(map, id);

        Bytes strings = pool.Chunk();
        Bytes out;
        Put16(out, 0x0003);
        Put16(out, 8);
        Put32(out, uint32_t(8 + strings.size() + map.size() + body.size()));
        Append(out, strings);
        Append(out, map);
        Append(out, body);
        return out;
    }

    Bytes IconResourceTable(const std::string& package, const std::string& path)
    {
        auto pool = [](const std::string& text) {
            StringPool one;
            one.Add(text);
            return one.Chunk();
        };
        Bytes types = pool("mipmap"), keys = pool("icon");

        Bytes spec;
        Put16(spec, 0x0202);
        Put16(spec, 16);
        Put32(spec, 20);
        Put32(spec, 1); // type id 1
        Put32(spec, 1); // one entry
        Put32(spec, 0x0100); // it varies with the density

        const uint32_t configSize = 64, header = 20 + configSize;
        Bytes type;
        Put16(type, 0x0201);
        Put16(type, uint16_t(header));
        Put32(type, header + 4 + 8 + 8);
        Put32(type, 1); // type id 1
        Put32(type, 1); // one entry
        Put32(type, header + 4);
        Bytes config(configSize, 0);
        config[0] = uint8_t(configSize);
        config[14] = uint8_t(640 & 0xff); // xxxhdpi
        config[15] = uint8_t(640 >> 8);
        config[24] = 4; // -v4, as density qualifiers imply
        Append(type, config);
        Put32(type, 0); // the entry's offset
        Put16(type, 8);
        Put16(type, 0);
        Put32(type, 0); // key "icon"
        Put16(type, 8); // the value
        type.push_back(0);
        type.push_back(uint8_t(XmlAttribute::Type::String));
        Put32(type, 0); // the path, string 0 of the table's pool

        std::u16string name = Utf16(package);
        if (name.size() >= 128)
            throw std::runtime_error("the package name is too long");
        const uint32_t packageHeader = 288;
        Bytes pkg;
        Put16(pkg, 0x0200);
        Put16(pkg, uint16_t(packageHeader));
        Put32(pkg, uint32_t(packageHeader + types.size() + keys.size() + spec.size() + type.size()));
        Put32(pkg, IconResource >> 24);
        for (size_t i = 0; i < 128; i++)
            Put16(pkg, i < name.size() ? name[i] : 0);
        Put32(pkg, packageHeader); // type strings
        Put32(pkg, 1);             // last public type
        Put32(pkg, uint32_t(packageHeader + types.size())); // key strings
        Put32(pkg, 1);                                      // last public key
        Put32(pkg, 0);                                      // type id offset
        Append(pkg, types);
        Append(pkg, keys);
        Append(pkg, spec);
        Append(pkg, type);

        Bytes values = pool(path);
        Bytes out;
        Put16(out, 0x0002);
        Put16(out, 12);
        Put32(out, uint32_t(12 + values.size() + pkg.size()));
        Put32(out, 1); // one package
        Append(out, values);
        Append(out, pkg);
        return out;
    }

    void WriteSignedApk(
        const fs::path& out, const std::vector<ZipEntry>& entries, const SigningKey& key, uint32_t minSdk)
    {
        fs::path part = out;
        part += ".part";
        std::error_code error;
        fs::remove(part, error);
        Bytes central;
        uint64_t offset = 0;
        {
            std::ofstream zip(part, std::ios::binary | std::ios::trunc);
            if (!zip)
                throw std::runtime_error("cannot write " + part.string());
            std::vector<char> buffer(ChunkSize);
            for (const ZipEntry& entry : entries)
            {
                uint64_t size = entry.data.empty() ? fs::file_size(entry.file) : entry.data.size();
                if (size >= 0xffffffffu || offset >= 0xffffffffu)
                    throw std::runtime_error("the APK is over 4 GB");
                // The data's offset is a multiple of the alignment: padding in an extra field (0xd935, the alignment).
                size_t fixed = 30 + entry.name.size();
                size_t pad = (entry.alignment - (offset + fixed) % entry.alignment) % entry.alignment;
                while (pad != 0 && pad < 6)
                    pad += entry.alignment;
                Bytes header;
                Put32(header, 0x04034b50);
                Put16(header, 10); // version needed: stored
                Put16(header, 0);  // flags
                Put16(header, 0);  // stored
                Put16(header, 0);  // time
                Put16(header, 0x21); // 1980-01-01
                size_t crcAt = header.size();
                Put32(header, 0);
                Put32(header, uint32_t(size));
                Put32(header, uint32_t(size));
                Put16(header, uint32_t(entry.name.size()));
                Put16(header, uint32_t(pad));
                header.insert(header.end(), entry.name.begin(), entry.name.end());
                if (pad != 0)
                {
                    Put16(header, 0xd935);
                    Put16(header, uint32_t(pad - 4));
                    Put16(header, entry.alignment);
                    header.resize(header.size() + pad - 6, 0);
                }
                uint32_t crc = 0;
                std::streampos headerAt = zip.tellp();
                Write(zip, header);
                if (!entry.data.empty())
                {
                    crc = Crc32(0, entry.data.data(), entry.data.size());
                    Write(zip, entry.data);
                }
                else
                {
                    std::ifstream in(entry.file, std::ios::binary);
                    uint64_t copied = 0;
                    while (in)
                    {
                        in.read(buffer.data(), std::streamsize(buffer.size()));
                        size_t got = size_t(in.gcount());
                        crc = Crc32(crc, reinterpret_cast<const uint8_t*>(buffer.data()), got);
                        zip.write(buffer.data(), std::streamsize(got));
                        copied += got;
                    }
                    if (copied != size)
                        throw std::runtime_error("cannot read " + entry.file.string());
                }
                std::streampos end = zip.tellp();
                Bytes crcBytes;
                Put32(crcBytes, crc);
                zip.seekp(headerAt + std::streamoff(crcAt));
                Write(zip, crcBytes);
                zip.seekp(end);

                Put32(central, 0x02014b50);
                Put16(central, 20); // made by: MS-DOS, 2.0
                Put16(central, 10);
                Put16(central, 0);
                Put16(central, 0);
                Put16(central, 0);
                Put16(central, 0x21);
                Put32(central, crc);
                Put32(central, uint32_t(size));
                Put32(central, uint32_t(size));
                Put16(central, uint32_t(entry.name.size()));
                Put16(central, 0); // extra
                Put16(central, 0); // comment
                Put16(central, 0); // disk
                Put16(central, 0); // internal attributes
                Put32(central, 0); // external attributes
                Put32(central, uint32_t(offset));
                central.insert(central.end(), entry.name.begin(), entry.name.end());
                offset += header.size() + size;
            }
            if (!zip.flush())
                throw std::runtime_error("cannot write " + part.string());
        }

        auto endOfCentral = [&](uint64_t centralOffset) {
            Bytes eocd;
            Put32(eocd, 0x06054b50);
            Put16(eocd, 0);
            Put16(eocd, 0);
            Put16(eocd, uint32_t(entries.size()));
            Put16(eocd, uint32_t(entries.size()));
            Put32(eocd, uint32_t(central.size()));
            Put32(eocd, uint32_t(centralOffset));
            Put16(eocd, 0);
            return eocd;
        };

        // The digest covers the entries, the central directory, and the end record as if the signing block were
        // not there (its central directory offset is the block's).
        ContentDigest digest;
        {
            std::ifstream in(part, std::ios::binary);
            std::vector<char> buffer(ChunkSize);
            for (uint64_t at = 0; at < offset; at += ChunkSize)
            {
                size_t size = size_t(std::min<uint64_t>(ChunkSize, offset - at));
                if (!in.read(buffer.data(), std::streamsize(size)))
                    throw std::runtime_error("cannot read " + part.string());
                digest.AddChunk(reinterpret_cast<const uint8_t*>(buffer.data()), size);
            }
        }
        digest.AddSection(central.data(), central.size());
        Bytes eocd = endOfCentral(offset);
        digest.AddSection(eocd.data(), eocd.size());
        Bytes block = SigningBlock(key, digest.Finish(), minSdk);

        {
            std::ofstream zip(part, std::ios::binary | std::ios::app);
            Write(zip, block);
            Write(zip, central);
            Write(zip, endOfCentral(offset + block.size()));
            if (!zip.flush())
                throw std::runtime_error("cannot write " + part.string());
        }
        fs::rename(part, out, error);
        if (error)
            throw std::runtime_error("cannot write " + out.string() + ": " + error.message());
    }
}
