// fs:USER: the game's RomFS, read raw as the program parses it itself, and its save data in a folder of the host's.
#include "disc/ctr.h"
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <filesystem>
#include <fstream>

namespace ctr
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr uint32_t NotFound = 0xC8804478, Exists = 0xC82044BE, Unsupported = 0xE0C046BE;
        constexpr uint32_t SelfNcch = 3, SaveData = 4;

        struct Path
        {
            uint32_t type = 0; // 1 empty, 2 binary, 3 ASCII, 4 UTF-16
            std::vector<uint8_t> bytes;
        };

        Path ReadPath(const Ipc& ipc, uint32_t type, uint32_t size, uint32_t address)
        {
            Path path{ type, std::vector<uint8_t>(std::min<uint32_t>(size, 0x400)) };
            for (uint32_t i = 0; i < path.bytes.size(); i++)
                path.bytes[i] = arm::Load<uint8_t>(ipc.Base(), address + i);
            return path;
        }

        // A save data path ("/a/b.bin") as a relative host path; empty when it climbs out or is not text.
        fs::path Relative(const Path& path)
        {
            std::string text;
            if (path.type == 3)
                for (const uint8_t c : path.bytes)
                {
                    if (c == 0)
                        break;
                    text += char(c);
                }
            else if (path.type == 4)
                for (size_t i = 0; i + 1 < path.bytes.size(); i += 2)
                {
                    const uint16_t c = uint16_t(path.bytes[i] | path.bytes[i + 1] << 8);
                    if (c == 0)
                        break;
                    text += c < 0x80 ? char(c) : '_';
                }
            else
                return {};
            fs::path relative;
            for (const fs::path& part : fs::path(text))
            {
                if (part == ".." || part.string().find(':') != std::string::npos)
                    return {};
                if (part != "/" && part != "." && !part.empty())
                    relative /= part;
            }
            return relative;
        }

        // An open file: a session of its own.
        class File : public StubService
        {
        public:
            File(Host& host, fs::path path) : StubService("fs file"), m_host(host), m_path(std::move(path)) {}
            // The RomFS's file system, from the game's file.
            explicit File(Host& host) : StubService("fs RomFS"), m_host(host), m_romFs(true) {}

            void Request(Kernel&, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0802: // Read(offset, size, buffer) -> bytes read
                {
                    const uint64_t offset = ipc.Double(1), size = ipc.Word(3);
                    const uint32_t address = ipc.Word(5);
                    uint64_t read = 0;
                    if (m_romFs)
                    {
                        const uint64_t total = m_host.title->RomFsSize();
                        read = offset < total ? std::min(size, total - offset) : 0;
                        if (read != 0 &&
                            !m_host.title->Read(m_host.title->RomFsOffset() + offset, ipc.Base() + address, read))
                            read = 0;
                    }
                    else
                    {
                        std::ifstream in(m_path, std::ios::binary);
                        in.seekg(std::streamoff(offset));
                        in.read(reinterpret_cast<char*>(ipc.Base() + address), std::streamsize(size));
                        read = uint64_t(std::max<std::streamsize>(in.gcount(), 0));
                    }
                    ipc.Reply(Success, { uint32_t(read) }, { ipc.Word(4), address });
                    break;
                }
                case 0x0803: // Write(offset, size, flush, buffer) -> bytes written
                {
                    if (m_romFs)
                    {
                        ipc.Reply(Unsupported, { 0 });
                        break;
                    }
                    const uint64_t offset = ipc.Double(1);
                    const uint32_t size = ipc.Word(3), address = ipc.Word(6);
                    std::fstream out(m_path, std::ios::binary | std::ios::in | std::ios::out);
                    out.seekp(std::streamoff(offset));
                    out.write(reinterpret_cast<const char*>(ipc.Base() + address), size);
                    ipc.Reply(out ? Success : NotFound, { out ? size : 0 }, { ipc.Word(5), address });
                    break;
                }
                case 0x0804: // GetSize -> size
                {
                    std::error_code error;
                    const uint64_t size = m_romFs ? m_host.title->RomFsSize() : fs::file_size(m_path, error);
                    ipc.Reply(Success, { uint32_t(size), uint32_t(size >> 32) });
                    break;
                }
                case 0x0805: // SetSize(size)
                {
                    std::error_code error;
                    if (!m_romFs)
                        fs::resize_file(m_path, ipc.Double(1), error);
                    ipc.Reply(m_romFs || error ? Unsupported : Success);
                    break;
                }
                case 0x0808: // Close
                case 0x0809: // Flush
                case 0x080A: // SetPriority
                    ipc.Reply(Success);
                    break;
                case 0x080B: // GetPriority
                    ipc.Reply(Success, { 0 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Host& m_host;
            fs::path m_path;
            bool m_romFs = false;
        };

        // An open directory of the save data.
        class Directory : public StubService
        {
        public:
            explicit Directory(fs::path path) : StubService("fs directory")
            {
                std::error_code error;
                for (const auto& entry : fs::directory_iterator(path, error))
                    m_entries.push_back(entry);
            }

            void Request(Kernel&, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0801: // Read(count, buffer) -> entries read, 0x228 bytes each
                {
                    const uint32_t count = ipc.Word(1), address = ipc.Word(3);
                    uint32_t read = 0;
                    for (; read < count && m_next < m_entries.size(); read++, m_next++)
                    {
                        uint8_t* entry = ipc.Base() + address + read * 0x228;
                        memset(entry, 0, 0x228);
                        const std::string name = m_entries[m_next].path().filename().string();
                        for (size_t i = 0; i < name.size() && i < 0x105; i++)
                            entry[i * 2] = uint8_t(name[i]);
                        std::error_code error;
                        const bool directory = m_entries[m_next].is_directory(error);
                        entry[0x21C] = directory ? 1 : 0;
                        const uint64_t size = directory ? 0 : m_entries[m_next].file_size(error);
                        memcpy(entry + 0x220, &size, 8);
                    }
                    ipc.Reply(Success, { read }, { ipc.Word(2), address });
                    break;
                }
                case 0x0802: // Close
                    ipc.Reply(Success);
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            std::vector<fs::directory_entry> m_entries;
            size_t m_next = 0;
        };

        class FileSystem : public StubService
        {
        public:
            explicit FileSystem(Host& host) : StubService("fs:USER"), m_host(host) {}

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0801: // Initialize
                case 0x0861: // InitializeWithSdkVersion
                case 0x0862: // SetPriority
                case 0x080D: // ControlArchive: commits the save data, already on disk
                case 0x080E: // CloseArchive
                    ipc.Reply(Success);
                    break;
                case 0x0863: // GetPriority
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x0817: // IsSdmcDetected
                case 0x0818: // IsSdmcWritable
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x084C: // FormatSaveData: an empty folder
                {
                    std::error_code error;
                    fs::remove_all(m_host.saveFolder, error);
                    fs::create_directories(m_host.saveFolder, error);
                    ipc.Reply(error ? Unsupported : Success);
                    break;
                }
                case 0x080C: // OpenArchive(id, path type, path size, -, path) -> archive
                {
                    const uint32_t id = ipc.Word(1);
                    if (id != SelfNcch && id != SaveData)
                    {
                        Kernel::Log("fs:USER: archive 0x%X is not there", id);
                        ipc.Reply(NotFound);
                        break;
                    }
                    if (id == SaveData)
                    {
                        std::error_code error;
                        fs::create_directories(m_host.saveFolder, error);
                    }
                    const uint64_t archive = m_nextArchive++;
                    m_archives[archive] = id;
                    ipc.Reply(Success, { uint32_t(archive), uint32_t(archive >> 32) });
                    break;
                }
                case 0x0802: // OpenFile(-, archive, path type, path size, flags, attributes, -, path) -> file
                {
                    const auto it = m_archives.find(ipc.Double(2));
                    Open(kernel, ipc, it == m_archives.end() ? 0 : it->second, Path{ 1, {} },
                        ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(9)), ipc.Word(6));
                    break;
                }
                case 0x0803: // OpenFileDirectly(-, archive id, archive path type and size, file path type and
                             // size, flags, attributes, -, archive path, -, file path) -> file
                    Open(kernel, ipc, ipc.Word(2), ReadPath(ipc, ipc.Word(3), ipc.Word(4), ipc.Word(10)),
                        ReadPath(ipc, ipc.Word(5), ipc.Word(6), ipc.Word(12)), ipc.Word(7));
                    break;
                case 0x0804: // DeleteFile(-, archive, path type, path size, -, path)
                {
                    std::error_code error;
                    const fs::path path = SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(7)));
                    ipc.Reply(!path.empty() && fs::remove(path, error) ? Success : NotFound);
                    break;
                }
                case 0x0808: // CreateFile(-, archive, path type, path size, attributes, size, -, path)
                {
                    const fs::path path =
                        SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(10)));
                    std::error_code error;
                    if (path.empty() || fs::exists(path, error))
                    {
                        ipc.Reply(path.empty() ? NotFound : Exists);
                        break;
                    }
                    std::ofstream(path, std::ios::binary).close();
                    fs::resize_file(path, ipc.Double(7), error);
                    ipc.Reply(error ? NotFound : Success);
                    break;
                }
                case 0x0809: // CreateDirectory(-, archive, path type, path size, attributes, -, path)
                {
                    const fs::path path = SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(8)));
                    std::error_code error;
                    ipc.Reply(!path.empty() && fs::create_directory(path, error) ? Success : Exists);
                    break;
                }
                case 0x080B: // OpenDirectory(archive, path type, path size, -, path) -> directory
                {
                    const fs::path path = SavePath(ipc.Double(1), ReadPath(ipc, ipc.Word(3), ipc.Word(4), ipc.Word(6)));
                    std::error_code error;
                    if (path.empty() || !fs::is_directory(path, error))
                    {
                        ipc.Reply(NotFound);
                        break;
                    }
                    auto session = std::make_shared<Session>();
                    session->service = std::make_shared<Directory>(path);
                    ipc.Reply(Success, {}, { Ipc::MoveHandles(1), kernel.Add(session) });
                    break;
                }
                case 0x0812: // GetFreeBytes(archive) -> bytes
                    ipc.Reply(Success, { 0x01000000, 0 });
                    break;
                case 0x0845: // GetFormatInfo(archive id, path) -> size, directories, files, duplicate
                    ipc.Reply(Success, { 0x20000, 16, 16, 0 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Host& m_host;
            std::map<uint64_t, uint32_t> m_archives;
            uint64_t m_nextArchive = 1;

            fs::path SavePath(uint64_t archive, const Path& path) const
            {
                const auto it = m_archives.find(archive);
                if (it == m_archives.end() || it->second != SaveData)
                    return {};
                const fs::path relative = Relative(path);
                return relative.empty() ? fs::path() : fs::path(m_host.saveFolder) / relative;
            }

            void Open(Kernel& kernel, Ipc& ipc, uint32_t archive, const Path&, const Path& file, uint32_t flags)
            {
                std::shared_ptr<Service> opened;
                if (archive == SelfNcch && file.type == 2 && file.bytes.size() >= 4 && file.bytes[0] == 0 &&
                    m_host.title->RomFsSize() != 0) // the binary path's first word: 0, the RomFS
                    opened = std::make_shared<File>(m_host);
                else if (archive == SaveData)
                {
                    const fs::path relative = Relative(file);
                    const fs::path path = fs::path(m_host.saveFolder) / relative;
                    std::error_code error;
                    if (!relative.empty() && !fs::exists(path, error) && (flags & 4) != 0)
                        std::ofstream(path, std::ios::binary).close();
                    if (!relative.empty() && fs::is_regular_file(path, error))
                        opened = std::make_shared<File>(m_host, path);
                }
                if (opened == nullptr)
                {
                    ipc.Reply(NotFound, {}, { Ipc::MoveHandles(1), 0 });
                    return;
                }
                auto session = std::make_shared<Session>();
                session->service = std::move(opened);
                ipc.Reply(Success, {}, { Ipc::MoveHandles(1), kernel.Add(session) });
            }
        };
    }

    std::shared_ptr<Service> MakeFs(Kernel&, Host& host, const std::string& name)
    {
        return name == "fs:USER" ? std::make_shared<FileSystem>(host) : nullptr;
    }
}
