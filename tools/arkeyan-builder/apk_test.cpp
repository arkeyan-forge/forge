// The APK writer: SHA-256, HMAC and ECDSA P-256 on published test vectors (FIPS 180, RFC 4231, RFC 6979), the
// certificate and the key file, the binary manifest read back, and a signed APK checked as a verifier would.
//   ArkeyanApkTest <scratch dir> [sample.apk [libgame.so classes.dex]]
// sample.apk: also writes a game's APK (package org.arkeyan.game.ssa), with a dummy library and dex or the given ones:
// tools/android/apk_check.sh checks it with the SDK's tools, tools/android/apk_device_test.sh makes it on a device.
#include "apk_package.h"
#include "game_apk.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace apk;

namespace
{
    int failures = 0;

    void Expect(bool ok, const std::string& what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL %s\n", what.c_str());
            ++failures;
        }
    }

    std::string Hex(const uint8_t* data, size_t size)
    {
        std::string out;
        char two[3];
        for (size_t i = 0; i < size; i++)
        {
            std::snprintf(two, sizeof(two), "%02X", data[i]);
            out += two;
        }
        return out;
    }

    template <size_t N>
    std::array<uint8_t, N> FromHex(const char* hex)
    {
        std::array<uint8_t, N> out{};
        for (size_t i = 0; i < N; i++)
        {
            unsigned value = 0;
            std::sscanf(hex + 2 * i, "%2x", &value);
            out[i] = uint8_t(value);
        }
        return out;
    }

    Bytes Text(const char* text) { return Bytes(text, text + std::strlen(text)); }

    uint32_t Get16(const Bytes& b, size_t at) { return uint32_t(b.at(at)) | uint32_t(b.at(at + 1)) << 8; }
    uint32_t Get32(const Bytes& b, size_t at) { return Get16(b, at) | Get16(b, at + 2) << 16; }
    uint64_t Get64(const Bytes& b, size_t at) { return Get32(b, at) | uint64_t(Get32(b, at + 4)) << 32; }

    Bytes Slice(const Bytes& b, size_t at, size_t size)
    {
        if (at + size > b.size())
            throw std::runtime_error("slice out of range");
        return Bytes(b.begin() + long(at), b.begin() + long(at + size));
    }

    // A uint32-prefixed field at `at`; moves `at` past it.
    Bytes Field(const Bytes& b, size_t& at)
    {
        size_t size = Get32(b, at);
        Bytes field = Slice(b, at + 4, size);
        at += 4 + size;
        return field;
    }

    // DER: the element at `at` (tag, start of content, content length); moves `at` past it.
    struct Der
    {
        uint8_t tag;
        size_t start, size;
    };

    Der ReadDer(const Bytes& b, size_t& at)
    {
        Der d{ b.at(at), 0, 0 };
        size_t length = b.at(at + 1);
        size_t header = 2;
        if (length & 0x80)
        {
            size_t count = length & 0x7f;
            length = 0;
            for (size_t i = 0; i < count; i++)
                length = length << 8 | b.at(at + 2 + i);
            header += count;
        }
        d.start = at + header;
        d.size = length;
        at = d.start + d.size;
        return d;
    }

    Signature FromDerSignature(const Bytes& der)
    {
        Signature sig{};
        size_t at = 0;
        Der seq = ReadDer(der, at);
        at = seq.start;
        for (int i = 0; i < 2; i++)
        {
            Der n = ReadDer(der, at);
            size_t skip = n.size > 32 ? n.size - 32 : 0;
            std::memcpy(sig.data() + 32 * i + (32 - (n.size - skip)), der.data() + n.start + skip, n.size - skip);
        }
        return sig;
    }

    void Hashes()
    {
        Sha256Digest abc = Sha256Raw("abc", 3);
        Expect(
            Hex(abc.data(), 32) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", "SHA-256 abc");
        Sha256Hasher hasher;
        hasher.Update("a", 1);
        hasher.Update("bc", 2);
        Expect(hasher.Finish() == abc, "SHA-256 in parts");
        Sha256Digest mac = HmacSha256(Text("Jefe"), Text("what do ya want for nothing?"));
        Expect(Hex(mac.data(), 32) == "5BDCC146BF60754E6A042426089575C75A003F089D2739839DEC58B964EC3843",
            "HMAC-SHA256, RFC 4231 case 2");
    }

    void Ecdsa()
    {
        // RFC 6979, A.2.5
        Scalar d = FromHex<32>("C9AFA9D845BA75166B5C215767B1D6934E50C3DB36E89B127B8A622B120F6721");
        PublicKey q{};
        Expect(P256PublicKey(d, q), "public key");
        Expect(Hex(q.data(), 65) == "0460FED4BA255A9D31C961EB74C6356D68C049B8923B61FA6CE669622E60F29FB6"
                                    "7903FE1008B8BC99A41AE9E95628BC64F2F1B20C2D7E9F5177A3C294D4462299",
            "public key of the RFC 6979 key");
        struct Case
        {
            const char* message;
            const char* rs;
        } cases[] = {
            { "sample", "EFD48B2AACB6A8FD1140DD9CD45E81D69D2C877B56AAF991C34D0EA84EAF3716"
                        "F7CB1C942D657C41D436C7A1B6E29F65F3E900DBB9AFF4064DC4AB2F843ACDA8" },
            { "test", "F1ABB023518351CD71D881567B1EA663ED3EFCF6C5132B354F28D3B0B7D38367"
                      "019F4113742A2B14BD25926B49C649155F267E60D3814B4C0CC84250E46F0083" },
        };
        for (const Case& c : cases)
        {
            Sha256Digest hash = Sha256Raw(c.message, std::strlen(c.message));
            Signature sig = P256Sign(d, hash);
            Expect(Hex(sig.data(), 64) == c.rs, std::string("RFC 6979 signature of ") + c.message);
            Expect(P256Verify(q, hash, sig), std::string("verify ") + c.message);
            Signature bad = sig;
            bad[40] ^= 1;
            Expect(!P256Verify(q, hash, bad), std::string("a changed signature fails, ") + c.message);
            Sha256Digest other = hash;
            other[0] ^= 1;
            Expect(!P256Verify(q, other, sig), std::string("another hash fails, ") + c.message);
            Expect(FromDerSignature(SignatureDer(sig)) == sig, std::string("DER round trip, ") + c.message);
        }
        // "test"'s s starts with 0x01: no padding byte; "sample"'s r starts with 0xEF: one.
        Bytes der = SignatureDer(P256Sign(d, Sha256Raw("sample", 6)));
        Expect(der.size() == 2 + 2 + 33 + 2 + 33, "DER integers get a 0 before a high bit");
        Scalar zero{};
        Expect(!P256PublicKey(zero, q), "0 is not a private key");
        Scalar order = FromHex<32>("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551");
        Expect(!P256PublicKey(order, q), "the group order is not a private key");
    }

    void Certificate(const fs::path& scratch)
    {
        fs::path file = scratch / "keys" / "apk.key";
        fs::remove_all(scratch / "keys");
        SigningKey key = LoadOrCreateKey(file);
        Expect(fs::exists(file), "the key file is written");
        SigningKey again = LoadOrCreateKey(file);
        Expect(again.privateKey == key.privateKey && again.certificate == key.certificate,
            "the key file reads back the same key");
        Expect(SelfSignedCertificate(key.privateKey) == key.certificate, "the certificate is the same for one key");

        // Certificate { tbs, algorithm, BIT STRING signature }, signed by its own key.
        const Bytes& cert = key.certificate;
        size_t at = 0;
        Der outer = ReadDer(cert, at);
        Expect(outer.tag == 0x30 && at == cert.size(), "certificate is one SEQUENCE");
        at = outer.start;
        size_t tbsAt = at;
        Der tbs = ReadDer(cert, at);
        Bytes tbsBytes = Slice(cert, tbsAt, at - tbsAt);
        ReadDer(cert, at);
        Der bits = ReadDer(cert, at);
        Expect(bits.tag == 0x03 && cert[bits.start] == 0, "signature is a BIT STRING");
        Bytes sigDer = Slice(cert, bits.start + 1, bits.size - 1);
        Expect(P256Verify(key.publicKey, Sha256Raw(tbsBytes.data(), tbsBytes.size()), FromDerSignature(sigDer)),
            "the certificate's signature verifies");
        Bytes spki = PublicKeyDer(key.publicKey);
        Expect(std::search(tbsBytes.begin(), tbsBytes.end(), spki.begin(), spki.end()) != tbsBytes.end(),
            "the certificate holds the public key");
        Expect(tbs.tag == 0x30, "tbsCertificate is a SEQUENCE");

        std::ofstream(scratch / "bad.key") << "format=1\nprivate=00\ncertificate=00\n";
        bool threw = false;
        try
        {
            LoadOrCreateKey(scratch / "bad.key");
        }
        catch (const std::runtime_error&)
        {
            threw = true;
        }
        Expect(threw, "a damaged key file is refused, not replaced");
    }

    XmlElement Manifest()
    {
        using A = XmlAttribute;
        XmlElement activity{ "activity",
            { A::String("name", attr::Name, "org.arkeyan.game.GameActivity"), A::Bool("exported", attr::Exported, true),
                A::Int("configChanges", attr::ConfigChanges, 0x40003fb4, A::Type::Hex),
                A::Int("theme", attr::Theme, 0x01030007, A::Type::Reference) },
            {} };
        XmlElement application{ "application",
            { A::String("label", attr::Label, "Spyro\xE2\x80\x99s Adventure"),
                A::Bool("hasCode", attr::HasCode, true) },
            { activity } };
        XmlElement root{ "manifest",
            { A::Int("versionCode", attr::VersionCode, 7), A::String("versionName", attr::VersionName, "1.2.3") },
            { XmlElement{ "uses-sdk",
                  { A::Int("targetSdkVersion", attr::TargetSdkVersion, 36),
                      A::Int("minSdkVersion", attr::MinSdkVersion, 28) },
                  {} },
                application } };
        XmlAttribute package;
        package.android = false;
        package.name = "package";
        package.text = "org.arkeyan.game.ssa";
        root.attributes.insert(root.attributes.begin(), package);
        return root;
    }

    // Reads the compiled manifest back: the strings, the resource map and each element's attributes.
    void BinaryManifest()
    {
        Bytes xml = BinaryXml(Manifest());
        Expect(Get16(xml, 0) == 0x0003 && Get32(xml, 4) == xml.size(), "XML chunk header and size");
        size_t at = 8;
        Expect(Get16(xml, at) == 0x0001, "string pool first");
        uint32_t count = Get32(xml, at + 8);
        uint32_t stringsStart = Get32(xml, at + 20);
        std::vector<std::u16string> strings;
        for (uint32_t i = 0; i < count; i++)
        {
            size_t s = at + stringsStart + Get32(xml, at + 28 + 4 * i);
            std::u16string text;
            for (uint32_t k = 0, n = Get16(xml, s); k < n; k++)
                text += char16_t(Get16(xml, s + 2 + 2 * k));
            Expect(Get16(xml, s + 2 + 2 * text.size()) == 0, "strings end with 0");
            strings.push_back(text);
        }
        auto ascii = [](const std::u16string& s) { return std::string(s.begin(), s.end()); };
        at += Get32(xml, at + 4);
        Expect(Get16(xml, at) == 0x0180, "resource map second");
        uint32_t ids = (Get32(xml, at + 4) - 8) / 4;
        Expect(ids == 10, "one resource id per android attribute");
        for (uint32_t i = 0; i + 1 < ids; i++)
            Expect(Get32(xml, at + 8 + 4 * i) < Get32(xml, at + 12 + 4 * i), "resource map sorted");
        Expect(ascii(strings[0]) == "theme" && Get32(xml, at + 8) == attr::Theme, "map index 0 is theme");
        at += Get32(xml, at + 4);
        Expect(Get16(xml, at) == 0x0100, "namespace start");
        Expect(ascii(strings[Get32(xml, at + 20)]) == "http://schemas.android.com/apk/res/android", "android URI");
        at += 24;
        int elements = 0;
        bool labelSeen = false;
        while (Get16(xml, at) != 0x0101)
        {
            uint32_t type = Get16(xml, at), size = Get32(xml, at + 4);
            if (type == 0x0102)
            {
                elements++;
                uint32_t n = Get16(xml, at + 28);
                uint32_t previous = 0;
                bool unnamedSeen = false;
                for (uint32_t i = 0; i < n; i++)
                {
                    size_t a = at + 36 + 20 * i;
                    uint32_t name = Get32(xml, a + 4);
                    uint32_t id = name < ids ? Get32(xml, 8 + Get32(xml, 12) + 8 + 4 * name) : 0;
                    if (id != 0)
                    {
                        Expect(!unnamedSeen && id > previous, "attributes sorted by resource id");
                        previous = id;
                    }
                    else
                        unnamedSeen = true;
                    Expect(Get16(xml, a + 12) == 8, "Res_value size");
                    if (ascii(strings[name]) == "label")
                    {
                        labelSeen = true;
                        Expect(xml[a + 15] == 0x03 && strings[Get32(xml, a + 8)] == u"Spyro’s Adventure",
                            "label is a UTF-16 string");
                    }
                    if (ascii(strings[name]) == "package")
                        Expect(Get32(xml, a) == 0xffffffffu, "package= has no namespace");
                    if (ascii(strings[name]) == "exported")
                        Expect(xml[a + 15] == 0x12 && Get32(xml, a + 16) == 0xffffffffu, "true is all ones");
                }
            }
            at += size;
        }
        Expect(elements == 4, "four elements");
        Expect(labelSeen, "label written");
        Expect(at + 24 == xml.size(), "namespace end closes the document");
    }

    // The signed APK as Android's verifier reads it.
    void SignedApk(const fs::path& scratch)
    {
        SigningKey key = LoadOrCreateKey(scratch / "keys" / "apk.key");
        Bytes big(2500000);
        for (size_t i = 0; i < big.size(); i++)
            big[i] = uint8_t(i * 7 + i / 977);
        fs::path lib = scratch / "libgame.so";
        std::ofstream(lib, std::ios::binary).write(reinterpret_cast<const char*>(big.data()), long(big.size()));
        std::vector<ZipEntry> entries = {
            { "AndroidManifest.xml", BinaryXml(Manifest()), {}, 4 },
            { "classes.dex", Text("dex\n035"), {}, 4 },
            { "lib/arm64-v8a/libgame.so", {}, lib, 16384 },
        };
        fs::path out = scratch / "test.apk";
        WriteSignedApk(out, entries, key, 28);
        Expect(!fs::exists(fs::path(out.string() + ".part")), "no .part left");
        std::ifstream in(out, std::ios::binary);
        Bytes apk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

        size_t eocd = apk.size() - 22;
        Expect(Get32(apk, eocd) == 0x06054b50, "end record last");
        uint32_t cdSize = Get32(apk, eocd + 12), cdOffset = Get32(apk, eocd + 16);
        Expect(cdOffset + cdSize == eocd, "central directory before the end record");
        Expect(Get16(apk, eocd + 10) == 3, "three entries");

        // Local headers: names, CRCs, the library's alignment.
        size_t cd = cdOffset;
        for (int i = 0; i < 3; i++)
        {
            Expect(Get32(apk, cd) == 0x02014b50, "central entry");
            uint32_t crc = Get32(apk, cd + 16), size = Get32(apk, cd + 20), local = Get32(apk, cd + 42);
            uint32_t nameSize = Get16(apk, cd + 28);
            std::string name(apk.begin() + long(cd + 46), apk.begin() + long(cd + 46 + nameSize));
            size_t data = local + 30 + Get16(apk, local + 26) + Get16(apk, local + 28);
            Expect(Get32(apk, local + 14) == crc, "local CRC matches, " + name);
            Expect(data % entries[size_t(i)].alignment == 0, "data aligned, " + name);
            Bytes expected = entries[size_t(i)].data.empty() ? big : entries[size_t(i)].data;
            Expect(Slice(apk, data, size) == expected, "data stored as given, " + name);
            cd += 46 + nameSize;
        }

        // The signing block right before the central directory.
        Expect(std::memcmp(apk.data() + cdOffset - 16, "APK Sig Block 42", 16) == 0, "signing block magic");
        uint64_t blockSize = Get64(apk, cdOffset - 24);
        size_t blockStart = cdOffset - size_t(blockSize) - 8;
        Expect(Get64(apk, blockStart) == blockSize, "block sizes agree");

        // The digest, computed here from the file.
        auto chunked = [](const Bytes& section, std::vector<Sha256Digest>& chunks) {
            for (size_t at = 0; at < section.size(); at += 1 << 20)
            {
                size_t n = std::min<size_t>(1 << 20, section.size() - at);
                Bytes chunk{ 0xa5, uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24) };
                chunk.insert(chunk.end(), section.begin() + long(at), section.begin() + long(at + n));
                chunks.push_back(Sha256Raw(chunk.data(), chunk.size()));
            }
        };
        std::vector<Sha256Digest> chunks;
        chunked(Slice(apk, 0, blockStart), chunks);
        chunked(Slice(apk, cdOffset, cdSize), chunks);
        Bytes end = Slice(apk, eocd, 22);
        for (int i = 0; i < 4; i++)
            end[16 + size_t(i)] = uint8_t(blockStart >> (8 * i));
        chunked(end, chunks);
        Expect(chunks.size() == 5, "five 1 MB chunks");
        Bytes top{ 0x5a, uint8_t(chunks.size()), 0, 0, 0 };
        for (const Sha256Digest& c : chunks)
            top.insert(top.end(), c.begin(), c.end());
        Sha256Digest topDigest = Sha256Raw(top.data(), top.size());
        Bytes expectedDigest(topDigest.begin(), topDigest.end());

        int schemes = 0;
        for (size_t at = blockStart + 8; at < cdOffset - 24;)
        {
            uint64_t pairSize = Get64(apk, at);
            uint32_t id = Get32(apk, at + 8);
            Bytes value = Slice(apk, at + 12, size_t(pairSize - 4));
            at += 8 + size_t(pairSize);
            bool v3 = id == V3BlockId;
            if (id != V2BlockId && !v3)
                continue;
            schemes++;
            std::string scheme = v3 ? "v3 " : "v2 ";
            size_t p = 0;
            Bytes signers = Field(value, p);
            size_t s = 0;
            Bytes signer = Field(signers, s);
            Expect(s == signers.size(), scheme + "one signer");
            size_t f = 0;
            Bytes signedData = Field(signer, f);
            if (v3)
            {
                Expect(Get32(signer, f) == 28 && Get32(signer, f + 4) == 0x7fffffff, "v3 SDK range");
                f += 8;
            }
            Bytes signatures = Field(signer, f);
            Bytes publicKey = Field(signer, f);
            Expect(publicKey == PublicKeyDer(key.publicKey), scheme + "public key");

            size_t g = 0;
            Bytes digests = Field(signedData, g);
            Bytes certificates = Field(signedData, g);
            size_t h = 0;
            Bytes digest = Field(digests, h);
            Expect(Get32(digest, 0) == EcdsaSha256, scheme + "digest algorithm");
            size_t dg = 4;
            Expect(Field(digest, dg) == expectedDigest, scheme + "content digest");
            size_t c = 0;
            Expect(Field(certificates, c) == key.certificate, scheme + "certificate");
            if (v3)
            {
                Expect(Get32(signedData, g) == 28 && Get32(signedData, g + 4) == 0x7fffffff, "v3 signed SDK range");
                g += 8;
            }
            Bytes attributes = Field(signedData, g);
            Expect(g == signedData.size(), scheme + "signed data fully read");
            if (!v3)
            {
                size_t a = 0;
                Bytes stripping = Field(attributes, a);
                Expect(Get32(stripping, 0) == 0xbeeff00d && Get32(stripping, 4) == 3, "v2 stripping protection");
            }
            size_t q = 0;
            Bytes signature = Field(signatures, q);
            Expect(Get32(signature, 0) == EcdsaSha256, scheme + "signature algorithm");
            size_t sg = 4;
            Bytes der = Field(signature, sg);
            Expect(P256Verify(key.publicKey, Sha256Raw(signedData.data(), signedData.size()), FromDerSignature(der)),
                scheme + "signature verifies");
        }
        Expect(schemes == 2, "v2 and v3 blocks");
    }

    const XmlElement* Child(const XmlElement& parent, const std::string& name, const std::string& androidName = "")
    {
        for (const XmlElement& child : parent.children)
        {
            if (child.name != name)
                continue;
            if (androidName.empty())
                return &child;
            for (const XmlAttribute& a : child.attributes)
                if (a.resourceId == attr::Name && a.text == androidName)
                    return &child;
        }
        return nullptr;
    }

    const XmlAttribute* Attribute(const XmlElement* element, uint32_t id)
    {
        if (element != nullptr)
            for (const XmlAttribute& a : element->attributes)
                if (a.resourceId == id)
                    return &a;
        return nullptr;
    }

    std::vector<std::string> ZipNames(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        Bytes zip((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        size_t eocd = zip.size() - 22;
        std::vector<std::string> names;
        for (size_t cd = Get32(zip, eocd + 16), i = 0; i < Get16(zip, eocd + 10); i++)
        {
            size_t nameSize = Get16(zip, cd + 28);
            names.emplace_back(zip.begin() + long(cd + 46), zip.begin() + long(cd + 46 + nameSize));
            cd += 46 + nameSize + Get16(zip, cd + 30) + Get16(zip, cd + 32);
        }
        return names;
    }

    // resources.arsc read back: one package 0x7f whose only entry, mipmap/icon, is the PNG's path.
    void IconTable()
    {
        Bytes table = IconResourceTable("org.arkeyan.game.ssa", "res/mipmap-xxxhdpi-v4/icon.png");
        Expect(Get16(table, 0) == 0x0002 && Get32(table, 4) == table.size() && Get32(table, 8) == 1, "table header");
        size_t pool = 12, package = pool + Get32(table, pool + 4);
        Expect(Get16(table, pool) == 0x0001 && Get32(table, pool + 8) == 1, "one value string");
        Expect(Get16(table, package) == 0x0200 && Get32(table, package + 8) == 0x7f, "package 0x7f");
        Expect(package + Get32(table, package + 4) == table.size(), "the package ends the table");
        size_t type = table.size() - 104;
        Expect(Get16(table, type) == 0x0201 && table[type + 8] == 1, "type 1 (mipmap) last");
        Expect(Get16(table, type + 20 + 14) == 640 && Get16(table, type + 20 + 24) == 4, "xxxhdpi-v4");
        Expect(table[type + 88 + 8 + 3] == 0x03 && Get32(table, type + 88 + 8 + 4) == 0, "icon is string 0");
        Expect(IconResource == 0x7f010000, "icon resource id");
    }

    void GameApkCase(const fs::path& scratch, const fs::path& sample, const fs::path& library, const fs::path& dex)
    {
        using namespace arkeyan_builder;
        Expect(GameApkPackage("swapforce") == "org.arkeyan.game.swapforce", "package name");
        Expect(GameApkVersionCode(1735689600 + 3600) == 60, "version code: minutes since 2025");
        Expect(GameApkVersionCode(0) == 1, "version code before 2025");
        Expect(GameApkVersionCode(1735689600 + 100LL * 365 * 24 * 3600) < 0x7fffffffu, "version code fits a century");

        GameApk game{ "ssa", "Spyro's Adventure", "0.9.16", 12345, scratch / "libgame.so", scratch / "classes.dex",
            {} };
        XmlElement manifest = GameApkManifest(game);
        Expect(manifest.attributes[0].name == "package" && manifest.attributes[0].text == "org.arkeyan.game.ssa",
            "manifest package");
        const XmlElement* application = Child(manifest, "application");
        const XmlElement* start =
            application ? Child(*application, "activity", "org.arkeyan.game.StartActivity") : nullptr;
        const XmlElement* play =
            application ? Child(*application, "activity", "org.arkeyan.game.GameActivity") : nullptr;
        Expect(start != nullptr && Child(*start, "intent-filter") != nullptr, "the start activity is the launcher's");
        Expect(Attribute(play, attr::Exported) && Attribute(play, attr::Exported)->value == 0,
            "the game activity is started only by the start activity");
        Expect(Attribute(application, attr::ExtractNativeLibs) &&
                   Attribute(application, attr::ExtractNativeLibs)->value == 0,
            "libgame.so stays in the APK");
        Expect(Child(manifest, "uses-permission", "android.permission.MANAGE_EXTERNAL_STORAGE") != nullptr,
            "all files access asked");
        Expect(Attribute(Child(manifest, "uses-permission", "android.permission.WRITE_EXTERNAL_STORAGE"),
                   attr::MaxSdkVersion) != nullptr,
            "the storage permission only before Android 11");
        Expect(Child(manifest, "uses-permission", "android.permission.INTERNET") != nullptr,
            "sockets allowed: RecompLauncher's channel is one on the device");
        Expect(Attribute(application, attr::Icon) == nullptr, "no icon without one");

        std::ofstream(game.classesDex, std::ios::binary) << "dex\n035";
        WriteGameApk(game, scratch / "keys" / "apk.key", scratch / "no-icon.apk");
        Expect(ZipNames(scratch / "no-icon.apk").size() == 3, "no icon: three entries");

        game.icon = scratch / "icon.png";
        std::ofstream(game.icon, std::ios::binary) << "\x89PNG\r\n\x1a\n";
        manifest = GameApkManifest(game);
        application = Child(manifest, "application");
        Expect(Attribute(application, attr::Icon) && Attribute(application, attr::Icon)->value == IconResource &&
                   Attribute(application, attr::Icon)->type == XmlAttribute::Type::Reference,
            "the application's icon is @mipmap/icon");
        WriteGameApk(game, scratch / "keys" / "apk.key", scratch / "icon.apk");
        std::vector<std::string> names = ZipNames(scratch / "icon.apk");
        Expect(std::count(names.begin(), names.end(), "resources.arsc") == 1 &&
                   std::count(names.begin(), names.end(), "res/mipmap-xxxhdpi-v4/icon.png") == 1,
            "icon: the table and the PNG");
        if (!sample.empty())
        {
            if (!library.empty())
            {
                game.library = library;
                game.classesDex = dex;
                game.versionCode = GameApkVersionCode(std::time(nullptr));
            }
            WriteGameApk(game, scratch / "keys" / "apk.key", sample);
            Expect(fs::file_size(sample) > fs::file_size(game.library), "sample APK written");
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: ArkeyanApkTest <scratch dir> [sample.apk]\n");
        return 2;
    }
    fs::path scratch = argv[1];
    fs::create_directories(scratch);
    try
    {
        Hashes();
        Ecdsa();
        Certificate(scratch);
        BinaryManifest();
        SignedApk(scratch);
        IconTable();
        GameApkCase(scratch, argc > 2 ? fs::path(argv[2]) : fs::path(), argc > 4 ? fs::path(argv[3]) : fs::path(),
            argc > 4 ? fs::path(argv[4]) : fs::path());
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL exception: %s\n", error.what());
        ++failures;
    }
    if (failures == 0)
        std::printf("apk: all passed\n");
    return failures == 0 ? 0 : 1;
}
