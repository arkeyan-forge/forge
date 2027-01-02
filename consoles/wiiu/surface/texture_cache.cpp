#include "wiiu/surface/texture_cache.h"
#include "d3d/pack_sampling.h"
#include "gpu/draw.h"
#include "host/art/xenos_texture.h"
#include "host/texture_pack.h"
#include "memory.h"
#include "host/atlas_glyphs.h"
#include "wiiu/guest.h"
#include "wiiu/surface/tile_mode.h"
#include "write_watch.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>

#define XXH_INLINE_ALL
#include <xxhash.h>

namespace wiiu::surface
{
    namespace
    {
        // GX2InvalidateMode
        constexpr uint32_t InvalidateTexture = 0x02, InvalidateColor = 0x10, InvalidateDepth = 0x20,
                           InvalidateCpu = 0x40;

        // Frames between two checks of a texture whose pages cannot be watched and that the game did not invalidate.
        constexpr uint64_t UnwatchedCheckFrames = 16;
        // Uploads in a row, a frame or two apart, after which a texture is a movie's or the game's own drawing: no pack.
        constexpr uint32_t DynamicStreak = 4;

        uint64_t g_frame = 1;
        uint64_t g_targetEpoch = 1; // moves when an address starts or stops being a target's
        uint64_t g_invalidatedAll = 0;
        uint64_t g_uploads = 0, g_uploadedBytes = 0;

        __attribute__((format(printf, 2, 3))) void LogOnce(uint64_t key, const char* format, ...)
        {
            static std::unordered_set<uint64_t> logged;
            if (!logged.insert(key).second)
                return;
            va_list args;
            va_start(args, format);
            vfprintf(stderr, format, args); // NOLINT(clang-analyzer-valist.Uninitialized)
            va_end(args);
        }

        bool Mapped(uint32_t address, uint64_t bytes)
        {
            const uint64_t end = address + bytes;
            auto within = [&](uint64_t from, uint64_t size) { return address >= from && end <= from + size; };
            return within(DataBase, Mem2End - DataBase) || within(HostBase, ForegroundBase - HostBase) ||
                   within(ForegroundBase, ForegroundSize) || within(Mem1Base, Mem1Size);
        }

        const uint8_t* Data(uint32_t address) { return static_cast<const uint8_t*>(g_memory.Translate(address)); }

        // 64 lines spread over the memory: tells whether the CPU reused it.
        uint64_t SampleHash(uint32_t address, uint32_t bytes)
        {
            constexpr uint32_t Lines = 64, Line = 64;
            if (!Mapped(address, bytes))
                return 0;
            if (bytes <= Lines * Line)
                return XXH3_64bits(Data(address), bytes);
            uint8_t sample[Lines * Line];
            const uint32_t stride = bytes / Lines / Line * Line;
            for (uint32_t i = 0; i < Lines; i++)
                memcpy(sample + i * Line, Data(address) + size_t(i) * stride, Line);
            return XXH3_64bits(sample, sizeof(sample));
        }

        struct Target
        {
            gpu::Texture* texture = nullptr;
            bool depth = false;
            bool lost = false;    // the CPU wrote the memory since: it is what counts
            bool touched = false; // invalidated: `sample` is to be checked
            uint32_t width = 0, height = 0, format = 0;
            uint32_t bytes = 0;
            uint64_t sample = 0, checked = 0;
        };
        std::map<uint32_t, Target> g_targets; // by the address of the level and slice

        struct Entry
        {
            TextureView view;
            HostFormat format;
            Level base;
            uint32_t address = 0, bytes = 0; // of the first level viewed, all slices
            uint32_t levels = 0;

            gpu::Texture* texture = nullptr;
            uint64_t hostHash = 0;  // what `texture` was made from
            uint64_t guestHash = 0; // of the guest's memory when last read
            uint64_t stamp = 0;     // writewatch::Watch before that
            bool read = false, dirty = false;
            uint8_t packScale = 0, packLevels = 0;
            uint64_t checked = 0, used = 0, nextCheck = 0, invalidatedAll = 0, targetEpoch = 0;
            uint64_t uploaded = 0;
            uint32_t streak = 0;
            uint32_t glyphs = 0; // wii::glyphs::Generation when `texture` was made, for an atlas of button pictures
            Target* target = nullptr;
        };
        std::unordered_map<uint64_t, std::unique_ptr<Entry>> g_entries; // by EntryKey
        std::multimap<uint32_t, Entry*> g_byAddress;
        uint32_t g_largestEntry = 0;

        struct Fast
        {
            Entry* entry;
            plume::RenderComponentMapping swizzle;
        };
        std::unordered_map<const TextureView*, Fast> g_fast;

        uint64_t EntryKey(const TextureView& view)
        {
            const Surface& s = view.surface;
            const uint32_t words[] = { s.dim, s.width, s.height, s.depth, s.mipLevels, s.format, s.aa,
                s.use & UseDepthBuffer, s.image, s.mipmaps, s.tileMode, s.swizzle & 0xFFFF, view.firstMip, view.numMips,
                view.firstSlice, view.numSlices };
            return XXH3_64bits(words, sizeof(words));
        }

        Entry* FindEntry(const TextureView& view)
        {
            std::unique_ptr<Entry>& entry = g_entries[EntryKey(view)];
            if (entry != nullptr)
                return entry.get();
            entry = std::make_unique<Entry>();
            entry->view = view;
            Surface& surface = entry->view.surface;
            surface.mipLevels = std::clamp(surface.mipLevels, 1u, MaxMipLevels);
            const uint32_t firstMip = std::min(view.firstMip, surface.mipLevels - 1);
            entry->view.firstMip = firstMip;
            entry->base = LevelLayout(surface, firstMip);
            entry->format = FormatOf(surface.format, false);
            const uint32_t width = std::max(surface.width >> firstMip, 1u),
                           height = std::max(surface.height >> firstMip, 1u);
            entry->levels = std::clamp(std::min(view.numMips, surface.mipLevels - firstMip), 1u,
                uint32_t(std::bit_width(std::max(width, height))));
            entry->address = LevelAddress(surface, firstMip);
            entry->bytes = entry->base.bytes;
            const bool deep = surface.dim == Dim3D && surface.depth > 1;
            if (entry->format.format == gpu::Format::UNKNOWN || deep || surface.aa != 0)
            {
                fprintf(stderr,
                    "[wiiu] surface: a texture the host cannot read: %ux%ux%u, format %03X, dim %u, aa %u\n",
                    surface.width, surface.height, surface.depth, surface.format, surface.dim, surface.aa);
                entry->format.format = gpu::Format::UNKNOWN; // a render target's texture may still answer
            }
            else if ((surface.format & 0x100) != 0)
                LogOnce(surface.format, "[wiiu] surface: integer texture format %03X read as a normalized one\n",
                    surface.format);
            g_byAddress.emplace(entry->address, entry.get());
            g_largestEntry = std::max(g_largestEntry, entry->bytes);
            return entry.get();
        }

        // Whether the target still is what its memory shows.
        bool Holds(Target& target, uint32_t address)
        {
            if (target.lost)
                return false;
            if (target.touched || target.checked != g_frame)
            {
                target.touched = false;
                target.checked = g_frame;
                if (SampleHash(address, target.bytes) != target.sample)
                {
                    target.lost = true;
                    g_targetEpoch++;
                    return false;
                }
            }
            return true;
        }

        Target* TargetOf(const Entry& entry)
        {
            const Surface& surface = entry.view.surface;
            const uint32_t address = entry.address + entry.base.sliceBytes * entry.view.firstSlice;
            const auto found = g_targets.find(address);
            if (found == g_targets.end() || found->second.lost)
                return nullptr;
            Target& target = found->second;
            const uint32_t width = std::max(surface.width >> entry.view.firstMip, 1u);
            const uint32_t height = std::max(surface.height >> entry.view.firstMip, 1u);
            if (target.width != width || target.height != height ||
                (!target.depth && ElementBytes(target.format) != ElementBytes(surface.format)))
            {
                LogOnce(uint64_t(address) << 32 | width << 16 | height,
                    "[wiiu] surface: %08X, a %ux%u target of format %03X, read as %ux%u of format %03X: from memory\n",
                    address, target.width, target.height, target.format, width, height, surface.format);
                return nullptr;
            }
            if (entry.levels > 1 || (surface.dim == DimCube && entry.view.numSlices > 1))
                LogOnce(uint64_t(address) << 32 | 1,
                    "[wiiu] surface: target %08X (%ux%u) sampled with %u levels, %u slices: its first one only\n",
                    address, width, height, entry.levels, entry.view.numSlices);
            return &target;
        }

        // The base level's first slice as RGBA8 with the first component in the low byte; empty when it cannot.
        std::vector<uint32_t> BaseRgba(const Entry& entry)
        {
            const uint32_t layout = entry.view.surface.format & 0x3F;
            const Level& level = entry.base;
            const uint32_t width = std::max(entry.view.surface.width >> entry.view.firstMip, 1u);
            const uint32_t height = std::max(entry.view.surface.height >> entry.view.firstMip, 1u);
            const bool blocks = layout == 49 || layout == 51;
            if (!blocks && entry.format.format != gpu::Format::R8G8B8A8_UNORM)
                return {};
            const size_t pitch = size_t(level.width) * level.elementBytes;
            std::vector<uint8_t> rows(pitch * level.height);
            Untile(level, entry.view.firstSlice, Data(entry.address), rows.data(), pitch);
            std::vector<uint32_t> rgba(size_t(width) * height);
            if (!blocks)
            {
                for (uint32_t y = 0; y < height; y++)
                    ConvertRow(entry.view.surface.format, &rows[y * pitch],
                        reinterpret_cast<uint8_t*>(&rgba[size_t(y) * width]), width);
                return rgba;
            }
            uint32_t texels[16];
            for (uint32_t y = 0; y < height; y += 4)
                for (uint32_t x = 0; x < width; x += 4)
                {
                    art::DecodeBlock(&rows[y / 4 * pitch + size_t(x / 4) * level.elementBytes],
                        layout == 51 ? art::TextureFormat::Dxt5 : art::TextureFormat::Dxt1, texels);
                    for (uint32_t i = 0; i < 16; i++)
                        if (x + i % 4 < width && y + i / 4 < height)
                            rgba[size_t(y + i / 4) * width + x + i % 4] = texels[i];
                }
            return rgba;
        }

        // --- Texture packs (host/texture_pack.h) ---

        // A texture's number in the packs' names: the Xbox 360's format numbers, so that a picture both editions store
        // alike has one name; false when packs do not cover the format.
        bool PackFormat(uint32_t format, uint32_t& number, dds::Format& file)
        {
            file = dds::Format::RGBA8;
            switch (format & 0x3F)
            {
            case 49: number = 18, file = dds::Format::BC1; return true;
            case 50: number = 19, file = dds::Format::BC2; return true;
            case 51: number = 20, file = dds::Format::BC3; return true;
            case 52: number = 59, file = dds::Format::BC4; return true;
            case 53: number = 49, file = dds::Format::BC5; return true;
            case 26: number = 6; return (format & TypeMask) == TypeUnorm;
            default: return false;
            }
        }

        gpu::Format HostFormatOf(dds::Format format, bool srgb)
        {
            switch (format)
            {
            case dds::Format::BC1: return srgb ? gpu::Format::BC1_UNORM_SRGB : gpu::Format::BC1_UNORM;
            case dds::Format::BC2: return srgb ? gpu::Format::BC2_UNORM_SRGB : gpu::Format::BC2_UNORM;
            case dds::Format::BC3: return srgb ? gpu::Format::BC3_UNORM_SRGB : gpu::Format::BC3_UNORM;
            case dds::Format::BC4: return gpu::Format::BC4_UNORM;
            case dds::Format::BC5: return gpu::Format::BC5_UNORM;
            default: return gpu::Format::R8G8B8A8_UNORM;
            }
        }

        const texpack::Replacement* FindPack(const Entry& entry, uint64_t guestHash)
        {
            uint32_t number;
            dds::Format file;
            const Surface& surface = entry.view.surface;
            if (!texpack::Active() || entry.streak >= DynamicStreak || entry.view.firstMip != 0 ||
                surface.dim != Dim2D || !PackFormat(surface.format, number, file))
                return nullptr;
            // The name of a content is found once; the same memory read with another shape is another texture.
            static std::unordered_map<uint64_t, uint64_t> names;
            const uint32_t shape[] = { number, surface.width, surface.height, surface.tileMode,
                surface.swizzle & 0xFFFF };
            auto [name, made] = names.try_emplace(XXH3_64bits_withSeed(shape, sizeof(shape), guestHash), 0);
            if (made)
            {
                const size_t pitch = size_t(entry.base.width) * entry.base.elementBytes;
                std::vector<uint8_t> rows(pitch * entry.base.height);
                Untile(entry.base, 0, Data(entry.address), rows.data(), pitch);
                name->second = texpack::ContentHash(number, surface.width, surface.height, rows.data(), rows.size());
                if (texpack::ShouldDump(name->second))
                    texpack::Dump(name->second, file, surface.width, surface.height, std::move(rows));
            }
            const texpack::Replacement* replacement = texpack::Find(name->second);
            texpack::NoteLookup(replacement != nullptr);
            return replacement;
        }

        // --- Uploads ---

        void MakeTexture(Entry& entry, const gpu::TextureDesc& desc)
        {
            if (entry.texture != nullptr)
            {
                const gpu::TextureDesc& now = gpu::Desc(entry.texture);
                if (now.width == desc.width && now.height == desc.height && now.mipLevels == desc.mipLevels &&
                    now.arraySize == desc.arraySize && now.format == desc.format && now.cube == desc.cube)
                    return;
                gpu::DestroyTexture(entry.texture);
            }
            entry.texture = gpu::CreateTexture(desc);
        }

        void UploadPack(Entry& entry, const texpack::Replacement& pack)
        {
            const bool srgb = (entry.view.surface.format & TypeMask) == TypeSrgb;
            MakeTexture(entry, { .width = pack.info.width,
                                   .height = pack.info.height,
                                   .mipLevels = pack.info.levels,
                                   .format = HostFormatOf(pack.info.format, srgb) });
            entry.packLevels = uint8_t(pack.info.levels);
            entry.packScale = uint8_t(d3d::PackScaleLog2(entry.view.surface.width, pack.info.width));
            for (uint32_t level = 0; level < pack.info.levels; level++)
                gpu::UploadTextureAsync(entry.texture, level, 0, [&pack, level](uint8_t* destination, uint32_t pitch) {
                    std::vector<uint8_t> data;
                    if (!texpack::ReadLevel(pack, level, data))
                        return;
                    const dds::LevelSize size =
                        dds::SizeOfLevel(pack.info.format, pack.info.width, pack.info.height, level);
                    for (uint32_t row = 0; row < size.rows; row++)
                        memcpy(destination + size_t(row) * pitch, data.data() + size_t(row) * size.rowBytes,
                            std::min(size.rowBytes, pitch));
                });
        }

        // The game's button pictures redrawn for the pad in use; false when the texture has none.
        bool UploadGlyphs(Entry& entry, uint64_t guestHash)
        {
            const uint32_t width = entry.view.surface.width, height = entry.view.surface.height;
            auto rgba = std::make_shared<std::vector<uint32_t>>(BaseRgba(entry));
            if (rgba->empty() ||
                !wii::glyphs::Redraw(guestHash, width, height, reinterpret_cast<uint8_t*>(rgba->data())))
                return false;
            MakeTexture(entry, { .width = width, .height = height, .format = gpu::Format::R8G8B8A8_UNORM });
            entry.packLevels = entry.packScale = 0;
            gpu::UploadTextureAsync(entry.texture, 0, 0, [rgba, width, height](uint8_t* destination, uint32_t pitch) {
                for (uint32_t y = 0; y < height; y++)
                    memcpy(destination + size_t(y) * pitch, &(*rgba)[size_t(y) * width], size_t(width) * 4);
            });
            return true;
        }

        void UploadGuest(Entry& entry)
        {
            const Surface& surface = entry.view.surface;
            const uint32_t firstMip = entry.view.firstMip;
            const bool cube = surface.dim == DimCube;
            const uint32_t slices = cube ? 6 : std::clamp(entry.view.numSlices, 1u, entry.base.slices);
            const uint32_t firstSlice = cube ? 0 : std::min(entry.view.firstSlice, entry.base.slices - slices);

            // Only the levels with memory: one left out would be sampled as whatever the host's memory held.
            std::array<Level, MaxMipLevels> layouts;
            uint32_t levels = 0;
            while (levels < entry.levels)
            {
                layouts[levels] = LevelLayout(surface, firstMip + levels);
                if (!Mapped(LevelAddress(surface, firstMip + levels), layouts[levels].bytes))
                    break;
                levels++;
            }
            if (levels < entry.levels)
                LogOnce(uint64_t(surface.image) << 32 | 2,
                    "[wiiu] surface: %08X (%ux%u): level %u has no memory (%08X)\n", surface.image, surface.width,
                    surface.height, firstMip + levels, LevelAddress(surface, firstMip + levels));
            if (levels == 0)
                return;

            MakeTexture(entry, { .width = std::max(surface.width >> firstMip, 1u),
                                   .height = std::max(surface.height >> firstMip, 1u),
                                   .mipLevels = levels,
                                   .arraySize = slices,
                                   .format = entry.format.format,
                                   .cube = cube });
            entry.packLevels = entry.packScale = 0;
            for (uint32_t index = 0; index < levels; index++)
            {
                // Copied now (the guest may write it later), untiled on a texture worker.
                const Level& level = layouts[index];
                const uint8_t* source = Data(LevelAddress(surface, firstMip + index));
                auto storage = std::make_shared<std::vector<uint8_t>>(source, source + level.bytes);
                g_uploadedBytes += level.bytes;
                for (uint32_t slice = 0; slice < slices; slice++)
                    gpu::UploadTextureAsync(entry.texture, index, slice,
                        [storage, level, format = surface.format, stored = firstSlice + slice](
                            uint8_t* destination, uint32_t pitch) {
                            // Upload memory is written once, in order.
                            thread_local std::vector<uint8_t> rows;
                            const size_t rowBytes = size_t(level.width) * level.elementBytes;
                            rows.resize(rowBytes * level.height);
                            Untile(level, stored, storage->data(), rows.data(), rowBytes);
                            for (uint32_t row = 0; row < level.height; row++)
                                ConvertRow(
                                    format, &rows[row * rowBytes], destination + size_t(row) * pitch, level.width);
                        });
            }
        }

        // The texture's memory as it is now, hashed again only when something may have written it.
        uint64_t GuestHash(Entry& entry)
        {
            const bool told = entry.dirty, everything = entry.invalidatedAll != g_invalidatedAll;
            entry.dirty = false;
            entry.invalidatedAll = g_invalidatedAll;
            const uint8_t* data = Data(entry.address);
            if (entry.read && !told &&
                (entry.stamp != 0 ? writewatch::Unchanged(data, entry.bytes, entry.stamp)
                                  : !everything && g_frame < entry.nextCheck))
            {
                if (!writewatch::Checking() || XXH3_64bits(data, entry.bytes) == entry.guestHash)
                    return entry.guestHash;
                fprintf(stderr, "[wiiu] surface: a write to %08X (%ux%u) was missed\n", entry.address,
                    entry.view.surface.width, entry.view.surface.height);
            }
            entry.stamp = writewatch::Watch(data, entry.bytes);
            entry.guestHash = XXH3_64bits(data, entry.bytes);
            entry.read = true;
            entry.nextCheck = g_frame + UnwatchedCheckFrames;
            return entry.guestHash;
        }

        void Validate(Entry& entry)
        {
            const uint64_t hash = GuestHash(entry);
            const Surface& surface = entry.view.surface;
            const bool atlas = surface.dim == Dim2D && entry.view.firstMip == 0 &&
                               wii::glyphs::Candidate(surface.width, surface.height);
            const uint32_t generation = atlas ? wii::glyphs::Generation() : 0;
            if (entry.texture != nullptr && entry.hostHash == hash && entry.glyphs == generation)
                return;
            entry.hostHash = hash;
            entry.glyphs = generation;
            if (atlas && UploadGlyphs(entry, hash))
                return;
            entry.streak = g_frame - entry.uploaded <= 2 ? entry.streak + 1 : 1;
            entry.uploaded = g_frame;
            g_uploads++;
            if (const texpack::Replacement* pack = FindPack(entry, hash))
                UploadPack(entry, *pack);
            else
                UploadGuest(entry);
        }

        Target* LiveTarget(uint32_t address)
        {
            const auto found = g_targets.find(address);
            return found != g_targets.end() && Holds(found->second, address) ? &found->second : nullptr;
        }

        uint32_t SliceAddress(const Surface& surface, uint32_t mip, uint32_t slice)
        {
            return LevelAddress(surface, mip) + LevelLayout(surface, mip).sliceBytes * slice;
        }

        // --- Copies ---

        // Host textures that hold copies of targets, by destination address, size and format.
        struct CopyTexture
        {
            gpu::Texture* texture = nullptr;
            uint64_t used = 0;
        };
        std::map<std::array<uint32_t, 4>, CopyTexture> g_copies;

        gpu::Texture* CopyTextureFor(uint32_t address, uint32_t width, uint32_t height, gpu::Format format)
        {
            auto& [texture, used] = g_copies[{ address, width, height, uint32_t(format) }];
            used = g_frame;
            if (texture == nullptr)
            {
                texture = gpu::CreateTexture({ .width = width,
                    .height = height,
                    .format = format,
                    .usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
                const float black[4] = {};
                if (texture != nullptr)
                    gpu::ClearColor(texture, black);
            }
            return texture;
        }

        struct Copy
        {
            uint32_t x, y, toX, toY, width, height; // texels
        };

        void CopyOnGpu(const Target& from, const Surface& destination, uint32_t mip, uint32_t slice, const Copy& copy)
        {
            const gpu::TextureDesc& source = gpu::Desc(from.texture);
            const uint32_t width = std::max(destination.width >> mip, 1u),
                           height = std::max(destination.height >> mip, 1u);
            const float scaleX = float(source.width) / float(from.width),
                        scaleY = float(source.height) / float(from.height);
            auto x = [scaleX](uint32_t texel) { return uint32_t(std::lround(float(texel) * scaleX)); };
            auto y = [scaleY](uint32_t texel) { return uint32_t(std::lround(float(texel) * scaleY)); };
            const gpu::Format format = from.depth ? gpu::Format::R32_FLOAT : source.format;
            const uint32_t address = SliceAddress(destination, mip, slice);

            // Into the target that lives there when it has the same pixels, else into a texture of ours.
            Target* to = LiveTarget(address);
            gpu::Texture* texture = nullptr;
            if (to != nullptr && !to->depth && to->texture != from.texture)
            {
                const gpu::TextureDesc& now = gpu::Desc(to->texture);
                if (now.width == x(width) && now.height == y(height) && now.format == format)
                    texture = to->texture;
            }
            if (texture == nullptr)
                texture = CopyTextureFor(address, x(width), y(height), format);
            if (texture == nullptr)
                return;
            const plume::RenderRect region(int32_t(x(copy.x)), int32_t(y(copy.y)),
                int32_t(std::min(x(copy.x + copy.width), source.width)),
                int32_t(std::min(y(copy.y + copy.height), source.height)));
            if (from.depth)
                gpu::ResolveDepth(texture, x(copy.toX), y(copy.toY), from.texture, region);
            else
                gpu::CopyTexture(texture, x(copy.toX), y(copy.toY), from.texture, region);
            RegisterTarget(destination, mip, slice, texture, false);
        }

        void CopyInMemory(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
            uint32_t mip, uint32_t slice, const Copy& copy)
        {
            const Level from = LevelLayout(source, sourceMip), to = LevelLayout(destination, mip);
            const uint32_t fromAddress = LevelAddress(source, sourceMip), toAddress = LevelAddress(destination, mip);
            const uint32_t bytes = from.elementBytes;
            if (bytes == 0 || bytes != to.elementBytes || !Mapped(fromAddress, from.bytes) ||
                !Mapped(toAddress, to.bytes))
            {
                LogOnce(uint64_t(source.format) << 32 | destination.format,
                    "[wiiu] surface: no copy from format %03X at %08X to format %03X at %08X\n", source.format,
                    fromAddress, destination.format, toAddress);
                return;
            }
            const uint32_t side = ElementSide(source.format), toSide = ElementSide(destination.format);
            const uint32_t x = copy.x / side, y = copy.y / side, toX = copy.toX / toSide, toY = copy.toY / toSide;
            const uint32_t width = std::min({ (copy.width + side - 1) / side, from.width - std::min(x, from.width),
                to.width - std::min(toX, to.width) });
            const uint32_t height = std::min({ (copy.height + side - 1) / side, from.height - std::min(y, from.height),
                to.height - std::min(toY, to.height) });
            const size_t fromPitch = size_t(from.width) * bytes, toPitch = size_t(to.width) * bytes;
            std::vector<uint8_t> rows(fromPitch * from.height), toRows(toPitch * to.height);
            Untile(from, sourceSlice, Data(fromAddress), rows.data(), fromPitch);
            if (width != to.width || height != to.height)
                Untile(to, slice, Data(toAddress), toRows.data(), toPitch);
            for (uint32_t row = 0; row < height; row++)
                memcpy(&toRows[(toY + row) * toPitch + size_t(toX) * bytes],
                    &rows[(y + row) * fromPitch + size_t(x) * bytes], size_t(width) * bytes);
            auto stored = static_cast<uint8_t*>(g_memory.Translate(toAddress));
            writewatch::WillWrite(stored, to.bytes);
            Tile(to, slice, stored, toRows.data(), toPitch);
            Invalidate(InvalidateCpu | InvalidateTexture, toAddress, to.bytes);
        }

        // A copy of a target into rows the CPU can read (a screenshot, a picture of a save).
        void ReadBack(const Target& from, const Surface& destination, uint32_t mip, uint32_t slice)
        {
            const Level level = LevelLayout(destination, mip);
            const uint32_t address = LevelAddress(destination, mip);
            std::vector<uint32_t> rgba;
            uint32_t width, height;
            if (from.depth || level.elementBytes != 4 || !Mapped(address, level.bytes) ||
                gpu::Desc(from.texture).format != gpu::Format::R8G8B8A8_UNORM)
            {
                LogOnce(uint64_t(address) << 32 | 3,
                    "[wiiu] surface: a target of format %03X is not read back to memory at %08X\n", from.format,
                    address);
                return;
            }
            LogOnce(uint64_t(address) << 32 | 4, "[wiiu] surface: a %ux%u target is read back to %08X\n", from.width,
                from.height, address);
            if (!gpu::ReadbackTexture(from.texture, rgba, width, height) || width == 0 || height == 0)
                return;
            std::vector<uint32_t> rows(size_t(level.width) * level.height);
            for (uint32_t y = 0; y < level.height; y++)
                for (uint32_t x = 0; x < level.width; x++)
                    rows[size_t(y) * level.width + x] =
                        rgba[size_t(std::min(y * height / from.height, height - 1)) * width +
                             std::min(x * width / from.width, width - 1)];
            auto stored = static_cast<uint8_t*>(g_memory.Translate(address));
            writewatch::WillWrite(stored, level.bytes);
            Tile(level, slice, stored, reinterpret_cast<const uint8_t*>(rows.data()), size_t(level.width) * 4);
        }

        void CopyOne(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
            uint32_t mip, uint32_t slice, const Copy& copy)
        {
            const Target* target = LiveTarget(SliceAddress(source, sourceMip, sourceSlice));
            if (target == nullptr)
            {
                CopyInMemory(source, sourceMip, sourceSlice, destination, mip, slice, copy);
                return;
            }
            if (destination.tileMode == TileLinearAligned || destination.tileMode == TileLinearSpecial)
                ReadBack(*target, destination, mip, slice);
            CopyOnGpu(*target, destination, mip, slice, copy);
        }

        template <typename Fn>
        void ForEntriesIn(uint32_t address, uint32_t size, Fn&& visit)
        {
            const uint64_t end = uint64_t(address) + size;
            for (auto it = g_byAddress.lower_bound(address > g_largestEntry ? address - g_largestEntry : 0);
                it != g_byAddress.end() && it->first < end; ++it)
                if (uint64_t(it->first) + it->second->bytes > address)
                    visit(*it->second);
        }
    }

    Surface Read(uint32_t guest)
    {
        Surface surface;
        uint32_t words[GuestSurfaceSize / 4];
        for (uint32_t i = 0; i < std::size(words); i++)
            words[i] = g_memory.Read<uint32_t>(guest + i * 4);
        memcpy(&surface, words, sizeof(surface));
        return surface;
    }

    void Write(uint32_t guest, const Surface& surface)
    {
        uint32_t words[GuestSurfaceSize / 4];
        memcpy(words, &surface, sizeof(surface));
        for (uint32_t i = 0; i < std::size(words); i++)
            g_memory.Write<uint32_t>(guest + i * 4, words[i]);
    }

    TextureView ReadTexture(uint32_t guest)
    {
        auto word = [guest](uint32_t offset) { return g_memory.Read<uint32_t>(guest + offset); };
        return { Read(guest), word(0x74), word(0x78), word(0x7C), word(0x80), word(0x84) };
    }

    Binding Lookup(const TextureView& view)
    {
        auto [fast, made] = g_fast.try_emplace(&view);
        if (made)
            fast->second = { FindEntry(view), Swizzle(view.compMap) };
        Entry& entry = *fast->second.entry;
        entry.used = g_frame;
        Binding binding{ .swizzle = fast->second.swizzle };

        if (entry.targetEpoch != g_targetEpoch)
        {
            entry.targetEpoch = g_targetEpoch;
            entry.target = TargetOf(entry);
        }
        if (entry.target != nullptr)
        {
            if (Holds(*entry.target, entry.address + entry.base.sliceBytes * entry.view.firstSlice))
            {
                binding.texture = entry.target->texture;
                binding.target = true;
                binding.depth = entry.target->depth;
                binding.srgbInShader = (view.surface.format & TypeMask) == TypeSrgb &&
                                       gpu::Desc(binding.texture).format == gpu::Format::R8G8B8A8_UNORM;
                return binding;
            }
            entry.target = nullptr;
            entry.dirty = true;
        }

        if (entry.format.format == gpu::Format::UNKNOWN || !Mapped(entry.address, entry.bytes))
            return binding;
        if (entry.checked != g_frame || entry.dirty || entry.invalidatedAll != g_invalidatedAll)
        {
            entry.checked = g_frame;
            Validate(entry);
        }
        binding.texture = entry.texture;
        binding.srgbInShader = entry.format.srgbInShader;
        binding.packScale = entry.packScale;
        binding.packLevels = entry.packLevels;
        return binding;
    }

    void RegisterTarget(const Surface& surface, uint32_t mip, uint32_t slice, gpu::Texture* texture, bool depth)
    {
        const Level level = LevelLayout(surface, mip);
        const uint32_t start = LevelAddress(surface, mip);
        if (texture == nullptr || start == 0)
            return;
        const uint32_t address = start + level.sliceBytes * slice;
        const uint32_t width = std::max(surface.width >> mip, 1u), height = std::max(surface.height >> mip, 1u);
        Target& target = g_targets[address];
        const bool same = target.texture == texture && target.depth == depth && target.width == width &&
                          target.height == height && target.format == surface.format && !target.lost;
        if (same && !target.touched && target.checked == g_frame)
            return;
        target = { .texture = texture,
            .depth = depth,
            .width = width,
            .height = height,
            .format = surface.format,
            .bytes = level.sliceBytes,
            .sample = SampleHash(address, level.sliceBytes),
            .checked = g_frame };
        if (!same)
            g_targetEpoch++;
    }

    void UnregisterTarget(gpu::Texture* texture)
    {
        if (std::erase_if(g_targets, [texture](const auto& item) { return item.second.texture == texture; }) != 0)
            g_targetEpoch++;
    }

    bool TargetLives(const gpu::Texture* texture)
    {
        return std::ranges::any_of(
            g_targets, [&](auto& item) { return item.second.texture == texture && Holds(item.second, item.first); });
    }

    gpu::Texture* TargetAt(uint32_t address)
    {
        const Target* target = LiveTarget(address);
        return target != nullptr ? target->texture : nullptr;
    }

    void Invalidate(uint32_t mode, uint32_t address, uint32_t size)
    {
        if ((mode & (InvalidateTexture | InvalidateColor | InvalidateDepth | InvalidateCpu)) == 0 || size == 0)
            return;
        if (address == 0 && size >= 0xFFFFFF00)
        {
            g_invalidatedAll++; // the watched textures answer at once, the others are hashed
            return;
        }
        ForEntriesIn(address, size, [](Entry& entry) { entry.dirty = true; });
        const uint64_t end = uint64_t(address) + size;
        // Targets are at most a few tens of MB: 4096 x 4096 texels of 4 bytes.
        for (auto it = g_targets.lower_bound(address > (64u << 20) ? address - (64u << 20) : 0);
            it != g_targets.end() && it->first < end; ++it)
            if (uint64_t(it->first) + it->second.bytes > address)
                it->second.touched = true;
    }

    void FrameDone()
    {
        g_frame++;
        if (g_frame % 64 != 0)
            return;
        for (auto& [key, entry] : g_entries)
            if (entry->texture != nullptr && g_frame - entry->used > UnusedFrames)
            {
                gpu::DestroyTexture(entry->texture);
                entry->texture = nullptr;
                entry->hostHash = 0;
                entry->packLevels = entry->packScale = 0;
            }
        std::erase_if(g_copies, [](const auto& item) {
            const CopyTexture& copy = item.second;
            if (g_frame - copy.used <= UnusedFrames || TargetLives(copy.texture))
                return false;
            UnregisterTarget(copy.texture);
            gpu::DestroyTexture(copy.texture);
            return true;
        });
    }

    void CopySurface(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
        uint32_t destinationMip, uint32_t destinationSlice)
    {
        auto size = [](uint32_t texels, uint32_t mip) { return std::max(texels >> mip, 1u); };
        CopyOne(source, sourceMip, sourceSlice, destination, destinationMip, destinationSlice,
            { 0, 0, 0, 0, std::min(size(source.width, sourceMip), size(destination.width, destinationMip)),
                std::min(size(source.height, sourceMip), size(destination.height, destinationMip)) });
    }

    void CopySurfaceEx(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
        uint32_t destinationMip, uint32_t destinationSlice, uint32_t count, const CopyRect* sourceRects,
        const int32_t (*destinationPoints)[2])
    {
        const int32_t width = int32_t(std::max(source.width >> sourceMip, 1u));
        const int32_t height = int32_t(std::max(source.height >> sourceMip, 1u));
        const int32_t toWidth = int32_t(std::max(destination.width >> destinationMip, 1u));
        const int32_t toHeight = int32_t(std::max(destination.height >> destinationMip, 1u));
        for (uint32_t i = 0; i < count; i++)
        {
            const CopyRect& rect = sourceRects[i];
            const int32_t left = std::clamp(rect.left, 0, width), top = std::clamp(rect.top, 0, height);
            const int32_t toX = std::clamp(destinationPoints[i][0], 0, toWidth);
            const int32_t toY = std::clamp(destinationPoints[i][1], 0, toHeight);
            const int32_t copyWidth = std::min(std::min(rect.right, width) - left, toWidth - toX);
            const int32_t copyHeight = std::min(std::min(rect.bottom, height) - top, toHeight - toY);
            if (copyWidth > 0 && copyHeight > 0)
                CopyOne(source, sourceMip, sourceSlice, destination, destinationMip, destinationSlice,
                    { uint32_t(left), uint32_t(top), uint32_t(toX), uint32_t(toY), uint32_t(copyWidth),
                        uint32_t(copyHeight) });
        }
    }

    CacheStats Stats()
    {
        const auto live = [](const auto& item) { return item.second->texture != nullptr; };
        return { size_t(std::count_if(g_entries.begin(), g_entries.end(), live)), g_targets.size(), g_uploads,
            g_uploadedBytes };
    }
}
