#include "apk_crypto.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>
#include <system_error>

namespace apk
{
    namespace
    {
        // A 256-bit number as eight 32-bit words, least significant first.
        struct N
        {
            uint32_t w[8] = {};
        };

        N FromBytes(const uint8_t* bytes)
        {
            N n;
            for (int i = 0; i < 32; i++)
                n.w[7 - i / 4] |= uint32_t(bytes[i]) << (24 - 8 * (i % 4));
            return n;
        }

        void ToBytes(const N& n, uint8_t* bytes)
        {
            for (int i = 0; i < 32; i++)
                bytes[i] = uint8_t(n.w[7 - i / 4] >> (24 - 8 * (i % 4)));
        }

        N FromHex(const char* hex)
        {
            uint8_t bytes[32];
            for (int i = 0; i < 32; i++)
            {
                auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
                bytes[i] = uint8_t(nibble(hex[2 * i]) << 4 | nibble(hex[2 * i + 1]));
            }
            return FromBytes(bytes);
        }

        bool IsZero(const N& a)
        {
            uint32_t any = 0;
            for (uint32_t word : a.w)
                any |= word;
            return any == 0;
        }

        // a < b
        bool Less(const N& a, const N& b)
        {
            for (int i = 7; i >= 0; i--)
                if (a.w[i] != b.w[i])
                    return a.w[i] < b.w[i];
            return false;
        }

        uint32_t AddInto(N& a, const N& b)
        {
            uint64_t carry = 0;
            for (int i = 0; i < 8; i++)
            {
                carry += uint64_t(a.w[i]) + b.w[i];
                a.w[i] = uint32_t(carry);
                carry >>= 32;
            }
            return uint32_t(carry);
        }

        uint32_t SubInto(N& a, const N& b)
        {
            int64_t borrow = 0;
            for (int i = 0; i < 8; i++)
            {
                int64_t d = int64_t(a.w[i]) - b.w[i] + borrow;
                a.w[i] = uint32_t(d);
                borrow = d < 0 ? -1 : 0;
            }
            return uint32_t(-borrow);
        }

        // Arithmetic modulo an odd m in Montgomery form (R = 2^256).
        struct Field
        {
            N m;
            uint32_t inv = 0; // -m^-1 mod 2^32
            N one;            // R mod m
            N r2;             // R^2 mod m

            explicit Field(const char* hex) : m(FromHex(hex))
            {
                uint32_t x = 1;
                for (int i = 0; i < 5; i++)
                    x *= 2 - m.w[0] * x;
                inv = 0u - x;
                N v;
                v.w[0] = 1;
                for (int i = 0; i < 512; i++)
                {
                    v = Add(v, v);
                    if (i == 255)
                        one = v;
                }
                r2 = v;
            }

            N Add(N a, const N& b) const
            {
                uint32_t carry = AddInto(a, b);
                if (carry != 0 || !Less(a, m))
                    SubInto(a, m);
                return a;
            }

            N Sub(N a, const N& b) const
            {
                if (SubInto(a, b) != 0)
                    AddInto(a, m);
                return a;
            }

            N Mul(const N& a, const N& b) const
            {
                uint32_t t[10] = {};
                for (int i = 0; i < 8; i++)
                {
                    uint64_t c = 0;
                    for (int j = 0; j < 8; j++)
                    {
                        c += uint64_t(t[j]) + uint64_t(a.w[j]) * b.w[i];
                        t[j] = uint32_t(c);
                        c >>= 32;
                    }
                    c += t[8];
                    t[8] = uint32_t(c);
                    t[9] = uint32_t(c >> 32);
                    uint32_t q = t[0] * inv;
                    c = uint64_t(t[0]) + uint64_t(q) * m.w[0];
                    c >>= 32;
                    for (int j = 1; j < 8; j++)
                    {
                        c += uint64_t(t[j]) + uint64_t(q) * m.w[j];
                        t[j - 1] = uint32_t(c);
                        c >>= 32;
                    }
                    c += t[8];
                    t[7] = uint32_t(c);
                    t[8] = t[9] + uint32_t(c >> 32);
                }
                N r;
                std::memcpy(r.w, t, sizeof(r.w));
                if (t[8] != 0 || !Less(r, m))
                    SubInto(r, m);
                return r;
            }

            // Below 2^256 < 2m: one subtraction brings any value under m.
            N Reduce(N a) const
            {
                if (!Less(a, m))
                    SubInto(a, m);
                return a;
            }

            N ToMont(const N& a) const { return Mul(Reduce(a), r2); }

            N FromMont(const N& a) const
            {
                N plain;
                plain.w[0] = 1;
                return Mul(a, plain);
            }

            // a^(m-2): the inverse of a (Fermat; m is prime), in Montgomery form.
            N Inverse(const N& a) const
            {
                N e = m;
                N two;
                two.w[0] = 2;
                SubInto(e, two);
                N r = one;
                for (int i = 255; i >= 0; i--)
                {
                    r = Mul(r, r);
                    if ((e.w[i / 32] >> (i % 32)) & 1)
                        r = Mul(r, a);
                }
                return r;
            }
        };

        const Field& P()
        {
            static const Field field("FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF");
            return field;
        }

        const Field& Order()
        {
            static const Field field("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551");
            return field;
        }

        // Jacobian coordinates in P's Montgomery form; Z = 0 is the point at infinity.
        struct Point
        {
            N x, y, z;
        };

        Point Double(const Point& a)
        {
            const Field& f = P();
            if (IsZero(a.z))
                return a;
            // a = -3: alpha = 3 (X - Z^2)(X + Z^2).
            N delta = f.Mul(a.z, a.z);
            N gamma = f.Mul(a.y, a.y);
            N beta = f.Mul(a.x, gamma);
            N t = f.Mul(f.Sub(a.x, delta), f.Add(a.x, delta));
            N alpha = f.Add(f.Add(t, t), t);
            N beta4 = f.Add(beta, beta);
            beta4 = f.Add(beta4, beta4);
            Point r;
            r.x = f.Sub(f.Mul(alpha, alpha), f.Add(beta4, beta4));
            N yz = f.Add(a.y, a.z);
            r.z = f.Sub(f.Sub(f.Mul(yz, yz), gamma), delta);
            N gamma2 = f.Mul(gamma, gamma);
            N gamma8 = f.Add(gamma2, gamma2);
            gamma8 = f.Add(gamma8, gamma8);
            gamma8 = f.Add(gamma8, gamma8);
            r.y = f.Sub(f.Mul(alpha, f.Sub(beta4, r.x)), gamma8);
            return r;
        }

        Point Add(const Point& a, const Point& b)
        {
            const Field& f = P();
            if (IsZero(a.z))
                return b;
            if (IsZero(b.z))
                return a;
            N z1z1 = f.Mul(a.z, a.z);
            N z2z2 = f.Mul(b.z, b.z);
            N u1 = f.Mul(a.x, z2z2);
            N u2 = f.Mul(b.x, z1z1);
            N s1 = f.Mul(f.Mul(a.y, b.z), z2z2);
            N s2 = f.Mul(f.Mul(b.y, a.z), z1z1);
            N h = f.Sub(u2, u1);
            N rr = f.Sub(s2, s1);
            if (IsZero(h))
                return IsZero(rr) ? Double(a) : Point{};
            rr = f.Add(rr, rr);
            N h2 = f.Add(h, h);
            N i = f.Mul(h2, h2);
            N j = f.Mul(h, i);
            N v = f.Mul(u1, i);
            Point r;
            r.x = f.Sub(f.Sub(f.Mul(rr, rr), j), f.Add(v, v));
            N s1j = f.Mul(s1, j);
            r.y = f.Sub(f.Mul(rr, f.Sub(v, r.x)), f.Add(s1j, s1j));
            N zz = f.Add(a.z, b.z);
            r.z = f.Mul(f.Sub(f.Sub(f.Mul(zz, zz), z1z1), z2z2), h);
            return r;
        }

        // k * a, k a plain number; a double and an addition for every bit.
        Point Multiply(const N& k, const Point& a)
        {
            Point r{};
            for (int i = 255; i >= 0; i--)
            {
                r = Double(r);
                Point sum = Add(r, a);
                if ((k.w[i / 32] >> (i % 32)) & 1)
                    r = sum;
            }
            return r;
        }

        // Affine x and y, plain numbers; false at infinity.
        bool Affine(const Point& a, N& x, N& y)
        {
            const Field& f = P();
            if (IsZero(a.z))
                return false;
            N zi = f.Inverse(a.z);
            N zi2 = f.Mul(zi, zi);
            x = f.FromMont(f.Mul(a.x, zi2));
            y = f.FromMont(f.Mul(a.y, f.Mul(zi2, zi)));
            return true;
        }

        Point Generator()
        {
            const Field& f = P();
            return { f.ToMont(FromHex("6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296")),
                f.ToMont(FromHex("4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5")), f.one };
        }

        bool ValidScalar(const N& k) { return !IsZero(k) && Less(k, Order().m); }

        // y^2 = x^3 - 3x + b
        bool OnCurve(const N& x, const N& y)
        {
            const Field& f = P();
            if (!Less(x, f.m) || !Less(y, f.m))
                return false;
            N mx = f.ToMont(x);
            N my = f.ToMont(y);
            N b = f.ToMont(FromHex("5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B"));
            N rhs = f.Mul(f.Mul(mx, mx), mx);
            N x3 = f.Add(f.Add(mx, mx), mx);
            rhs = f.Add(f.Sub(rhs, x3), b);
            N lhs = f.Mul(my, my);
            return std::memcmp(lhs.w, rhs.w, sizeof(lhs.w)) == 0;
        }

        Bytes Concat(std::initializer_list<const Bytes*> parts)
        {
            Bytes all;
            for (const Bytes* part : parts)
                all.insert(all.end(), part->begin(), part->end());
            return all;
        }

        // --- DER ---

        Bytes Tlv(uint8_t tag, const Bytes& content)
        {
            Bytes out{ tag };
            size_t size = content.size();
            if (size < 0x80)
                out.push_back(uint8_t(size));
            else
            {
                Bytes length;
                for (; size != 0; size >>= 8)
                    length.insert(length.begin(), uint8_t(size));
                out.push_back(uint8_t(0x80 | length.size()));
                out.insert(out.end(), length.begin(), length.end());
            }
            out.insert(out.end(), content.begin(), content.end());
            return out;
        }

        Bytes Sequence(std::initializer_list<Bytes> items)
        {
            Bytes content;
            for (const Bytes& item : items)
                content.insert(content.end(), item.begin(), item.end());
            return Tlv(0x30, content);
        }

        // An INTEGER from unsigned big-endian bytes.
        Bytes Integer(const uint8_t* bytes, size_t size)
        {
            size_t first = 0;
            while (first + 1 < size && bytes[first] == 0)
                first++;
            Bytes content;
            if (bytes[first] & 0x80)
                content.push_back(0);
            content.insert(content.end(), bytes + first, bytes + size);
            return Tlv(0x02, content);
        }

        Bytes Oid(std::initializer_list<uint8_t> encoded) { return Tlv(0x06, Bytes(encoded)); }

        // 1.2.840.10045.4.3.2 ecdsa-with-SHA256, 1.2.840.10045.2.1 id-ecPublicKey, 1.2.840.10045.3.1.7 prime256v1,
        // 2.5.4.3 commonName
        Bytes EcdsaWithSha256() { return Sequence({ Oid({ 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 }) }); }

        Bytes Name(const std::string& commonName)
        {
            Bytes cn = Tlv(0x0C, Bytes(commonName.begin(), commonName.end()));
            return Sequence({ Tlv(0x31, Sequence({ Oid({ 0x55, 0x04, 0x03 }), cn })) });
        }

        Bytes Text(const char* text) { return Bytes(text, text + std::strlen(text)); }

        std::string Hex(const Bytes& bytes)
        {
            static const char digits[] = "0123456789abcdef";
            std::string hex;
            for (uint8_t b : bytes)
            {
                hex += digits[b >> 4];
                hex += digits[b & 15];
            }
            return hex;
        }

        bool FromHexText(const std::string& hex, Bytes& bytes)
        {
            if (hex.size() % 2 != 0)
                return false;
            bytes.clear();
            for (size_t i = 0; i < hex.size(); i += 2)
            {
                int value = 0;
                for (size_t j = i; j < i + 2; j++)
                {
                    char c = hex[j];
                    int nibble = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                    if (nibble < 0)
                        return false;
                    value = value * 16 + nibble;
                }
                bytes.push_back(uint8_t(value));
            }
            return true;
        }
    }

    Sha256Digest HmacSha256(const Bytes& key, const Bytes& message)
    {
        Bytes block(64, 0);
        if (key.size() > block.size())
        {
            Sha256Digest hashed = Sha256Raw(key.data(), key.size());
            std::copy(hashed.begin(), hashed.end(), block.begin());
        }
        else
            std::copy(key.begin(), key.end(), block.begin());
        Sha256Hasher inner;
        Bytes pad(64);
        for (size_t i = 0; i < 64; i++)
            pad[i] = block[i] ^ 0x36;
        inner.Update(pad.data(), pad.size());
        inner.Update(message.data(), message.size());
        Sha256Digest innerDigest = inner.Finish();
        Sha256Hasher outer;
        for (size_t i = 0; i < 64; i++)
            pad[i] = block[i] ^ 0x5c;
        outer.Update(pad.data(), pad.size());
        outer.Update(innerDigest.data(), innerDigest.size());
        return outer.Finish();
    }

    bool P256PublicKey(const Scalar& privateKey, PublicKey& publicKey)
    {
        N d = FromBytes(privateKey.data());
        N x, y;
        if (!ValidScalar(d) || !Affine(Multiply(d, Generator()), x, y))
            return false;
        publicKey[0] = 0x04;
        ToBytes(x, publicKey.data() + 1);
        ToBytes(y, publicKey.data() + 33);
        return true;
    }

    Signature P256Sign(const Scalar& privateKey, const Sha256Digest& hash)
    {
        const Field& n = Order();
        N d = FromBytes(privateKey.data());
        if (!ValidScalar(d))
            throw std::runtime_error("not a P-256 private key");
        N e = n.Reduce(FromBytes(hash.data()));
        // RFC 6979, section 3.2: the nonce from HMAC-SHA256 seeded with the key and the hash (reduced mod n).
        Bytes x(privateKey.begin(), privateKey.end());
        Bytes h(32);
        ToBytes(e, h.data());
        Bytes v(32, 0x01);
        Bytes k(32, 0x00);
        for (uint8_t round : { uint8_t(0x00), uint8_t(0x01) })
        {
            Bytes separator{ round };
            Sha256Digest next = HmacSha256(k, Concat({ &v, &separator, &x, &h }));
            k.assign(next.begin(), next.end());
            next = HmacSha256(k, v);
            v.assign(next.begin(), next.end());
        }
        for (;;)
        {
            Sha256Digest next = HmacSha256(k, v);
            v.assign(next.begin(), next.end());
            N nonce = FromBytes(v.data());
            if (ValidScalar(nonce))
            {
                N rx, ry;
                if (Affine(Multiply(nonce, Generator()), rx, ry))
                {
                    N r = n.Reduce(rx);
                    // s = k^-1 (e + r d) mod n
                    N s = n.Mul(n.Inverse(n.ToMont(nonce)), n.Add(n.ToMont(e), n.Mul(n.ToMont(r), n.ToMont(d))));
                    s = n.FromMont(s);
                    if (!IsZero(r) && !IsZero(s))
                    {
                        Signature signature;
                        ToBytes(r, signature.data());
                        ToBytes(s, signature.data() + 32);
                        return signature;
                    }
                }
            }
            Bytes zero{ 0x00 };
            next = HmacSha256(k, Concat({ &v, &zero }));
            k.assign(next.begin(), next.end());
            next = HmacSha256(k, v);
            v.assign(next.begin(), next.end());
        }
    }

    bool P256Verify(const PublicKey& publicKey, const Sha256Digest& hash, const Signature& signature)
    {
        const Field& n = Order();
        const Field& p = P();
        if (publicKey[0] != 0x04)
            return false;
        N qx = FromBytes(publicKey.data() + 1);
        N qy = FromBytes(publicKey.data() + 33);
        N r = FromBytes(signature.data());
        N s = FromBytes(signature.data() + 32);
        if (!OnCurve(qx, qy) || !ValidScalar(r) || !ValidScalar(s))
            return false;
        N e = n.Reduce(FromBytes(hash.data()));
        N w = n.Inverse(n.ToMont(s));
        N u1 = n.FromMont(n.Mul(n.ToMont(e), w));
        N u2 = n.FromMont(n.Mul(n.ToMont(r), w));
        Point q{ p.ToMont(qx), p.ToMont(qy), p.one };
        N x, y;
        if (!Affine(Add(Multiply(u1, Generator()), Multiply(u2, q)), x, y))
            return false;
        N v = n.Reduce(x);
        return std::memcmp(v.w, r.w, sizeof(v.w)) == 0;
    }

    Bytes SignatureDer(const Signature& signature)
    {
        return Sequence({ Integer(signature.data(), 32), Integer(signature.data() + 32, 32) });
    }

    Bytes PublicKeyDer(const PublicKey& publicKey)
    {
        Bytes bits{ 0x00 };
        bits.insert(bits.end(), publicKey.begin(), publicKey.end());
        return Sequence({ Sequence({ Oid({ 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01 }),
                              Oid({ 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07 }) }),
            Tlv(0x03, bits) });
    }

    Bytes SelfSignedCertificate(const Scalar& privateKey)
    {
        PublicKey publicKey;
        if (!P256PublicKey(privateKey, publicKey))
            throw std::runtime_error("not a P-256 private key");
        // The serial number: 8 bytes of the key's hash, positive.
        Sha256Digest keyHash = Sha256Raw(publicKey.data(), publicKey.size());
        keyHash[0] &= 0x7f;
        Bytes validity = Sequence({ Tlv(0x17, Text("250101000000Z")), Tlv(0x18, Text("21250101000000Z")) });
        Bytes name = Name("Arkeyan Launcher");
        // Version 3 ([0] EXPLICIT INTEGER 2), no extensions.
        Bytes tbs = Sequence({ Tlv(0xA0, Tlv(0x02, Bytes{ 0x02 })), Integer(keyHash.data(), 8), EcdsaWithSha256(), name,
            validity, name, PublicKeyDer(publicKey) });
        Bytes bits{ 0x00 };
        Bytes signature = SignatureDer(P256Sign(privateKey, Sha256Raw(tbs.data(), tbs.size())));
        bits.insert(bits.end(), signature.begin(), signature.end());
        return Sequence({ tbs, EcdsaWithSha256(), Tlv(0x03, bits) });
    }

    SigningKey LoadOrCreateKey(const std::filesystem::path& file)
    {
        namespace fs = std::filesystem;
        SigningKey key;
        std::error_code error;
        if (fs::exists(file, error))
        {
            std::ifstream in(file, std::ios::binary);
            std::string line;
            std::string privateHex, certificateHex, format;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                size_t equals = line.find('=');
                if (equals == std::string::npos)
                    continue;
                std::string name = line.substr(0, equals), value = line.substr(equals + 1);
                if (name == "format")
                    format = value;
                else if (name == "private")
                    privateHex = value;
                else if (name == "certificate")
                    certificateHex = value;
            }
            Bytes privateBytes;
            if (format != "1" || !FromHexText(privateHex, privateBytes) || privateBytes.size() != 32 ||
                !FromHexText(certificateHex, key.certificate) || key.certificate.empty())
                throw std::runtime_error("the APK signing key " + file.string() + " cannot be read");
            std::copy(privateBytes.begin(), privateBytes.end(), key.privateKey.begin());
            if (!P256PublicKey(key.privateKey, key.publicKey))
                throw std::runtime_error("the APK signing key " + file.string() + " is not a P-256 key");
            return key;
        }
        std::random_device random;
        do
        {
            for (size_t i = 0; i < key.privateKey.size(); i += 4)
            {
                uint32_t word = random();
                std::memcpy(key.privateKey.data() + i, &word, 4);
            }
        } while (!P256PublicKey(key.privateKey, key.publicKey));
        key.certificate = SelfSignedCertificate(key.privateKey);
        fs::create_directories(file.parent_path(), error);
        // Written aside, then renamed: a half-written key would lock every installed game out of its updates.
        fs::path part = file;
        part += ".part";
        {
            std::ofstream out(part, std::ios::binary | std::ios::trunc);
            out << "format=1\nprivate=" << Hex(Bytes(key.privateKey.begin(), key.privateKey.end()))
                << "\ncertificate=" << Hex(key.certificate) << "\n";
            if (!out.flush())
                throw std::runtime_error("cannot write the APK signing key " + part.string());
        }
        fs::permissions(part, fs::perms::owner_read | fs::perms::owner_write, error);
        fs::rename(part, file, error);
        if (error)
            throw std::runtime_error("cannot write the APK signing key " + file.string() + ": " + error.message());
        return key;
    }
}
