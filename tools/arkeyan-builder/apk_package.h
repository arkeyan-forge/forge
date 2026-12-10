// An APK written without the Android SDK: the binary XML of AndroidManifest.xml, the zip with its native library
// aligned for loading in place, and the APK Signature Scheme v2 and v3 blocks (source.android.com, "APK Signature
// Scheme v2", "v3"). The formats are Android's published ones; nothing here runs on the device but the builder.
#pragma once

#include "apk_crypto.h"

#include <filesystem>
#include <string>
#include <vector>

namespace apk
{
    // android:* resource ids (the platform's public attributes; aapt2 dump resources android.jar).
    namespace attr
    {
        constexpr uint32_t Theme = 0x01010000;
        constexpr uint32_t Label = 0x01010001;
        constexpr uint32_t Icon = 0x01010002;
        constexpr uint32_t Name = 0x01010003;
        constexpr uint32_t HasCode = 0x0101000c;
        constexpr uint32_t Exported = 0x01010010;
        constexpr uint32_t LaunchMode = 0x0101001d;
        constexpr uint32_t ScreenOrientation = 0x0101001e;
        constexpr uint32_t ConfigChanges = 0x0101001f;
        constexpr uint32_t MinSdkVersion = 0x0101020c;
        constexpr uint32_t VersionCode = 0x0101021b;
        constexpr uint32_t VersionName = 0x0101021c;
        constexpr uint32_t TargetSdkVersion = 0x01010270;
        constexpr uint32_t MaxSdkVersion = 0x01010271;
        constexpr uint32_t Required = 0x0101028e;
        constexpr uint32_t IsGame = 0x010103f4;
        constexpr uint32_t ExtractNativeLibs = 0x010104ea;
        constexpr uint32_t Version = 0x01010519;
        constexpr uint32_t AppCategory = 0x01010545;
        constexpr uint32_t RequestLegacyExternalStorage = 0x01010603;
    }

    struct XmlAttribute
    {
        enum class Type : uint8_t
        {
            Reference = 0x01,
            String = 0x03,
            Decimal = 0x10,
            Hex = 0x11,
            Boolean = 0x12,
        };
        bool android = true;     // in the android: namespace
        std::string name;
        uint32_t resourceId = 0; // 0: none (package=)
        Type type = Type::String;
        std::string text;        // Type::String
        uint32_t value = 0;      // the other types

        static XmlAttribute String(std::string name, uint32_t id, std::string text);
        static XmlAttribute Int(std::string name, uint32_t id, uint32_t value, Type type = Type::Decimal);
        static XmlAttribute Bool(std::string name, uint32_t id, bool value);
    };

    struct XmlElement
    {
        std::string name;
        std::vector<XmlAttribute> attributes;
        std::vector<XmlElement> children;
    };

    // The compiled form of a document whose root declares xmlns:android.
    Bytes BinaryXml(const XmlElement& root);

    // @mipmap/icon in IconResourceTable's package.
    constexpr uint32_t IconResource = 0x7f010000;

    // A resources.arsc with one resource, @mipmap/icon: the PNG stored at path, for xxxhdpi screens.
    Bytes IconResourceTable(const std::string& package, const std::string& path);

    struct ZipEntry
    {
        std::string name;
        Bytes data;                 // or
        std::filesystem::path file; // when data is empty
        uint32_t alignment = 4;     // of the stored data's offset
    };

    // The entries stored (uncompressed), then signed with v2 and v3. Written aside and renamed: an interrupted build
    // leaves no half APK. Throws std::runtime_error.
    void WriteSignedApk(
        const std::filesystem::path& out, const std::vector<ZipEntry>& entries, const SigningKey& key, uint32_t minSdk);

    // The block IDs and the algorithm (for the tests).
    constexpr uint32_t V2BlockId = 0x7109871a;
    constexpr uint32_t V3BlockId = 0xf05368c0;
    constexpr uint32_t EcdsaSha256 = 0x0201;
}
