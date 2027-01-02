// fs:USER: the game's RomFS, read raw as the program parses it itself, and its save data (save_data.h).
#include "disc/ctr.h"
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <algorithm>
#include <atomic>
#include <cstring>

namespace ctr
{
    namespace
    {
        constexpr uint32_t NotFound = 0xC8804478, Exists = 0xC82044BE, Unsupported = 0xE0C046BE;
        constexpr uint32_t SelfNcch = 3, SaveArchive = 4;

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

        // A save data path ("/a/b.bin") as SaveData takes it ("a/b.bin"); false when it climbs out or is not text.
        bool Relative(const Path& path, std::string& relative)
        {
            std::string text;
            const size_t step = path.type == 4 ? 2 : 1;
            if (path.type != 3 && path.type != 4)
                return false;
            for (size_t i = 0; i + step <= path.bytes.size(); i += step)
            {
                const uint16_t c = step == 2 ? uint16_t(path.bytes[i] | path.bytes[i + 1] << 8) : path.bytes[i];
                if (c == 0)
                    break;
                text += c >= 0x20 && c < 0x7F && std::strchr("\\:*?\"<>|", c) == nullptr ? char(c) : '_';
            }
            relative.clear();
            for (size_t start = 0; start <= text.size();)
            {
                const size_t end = std::min(text.find('/', start), text.size());
                const std::string part = text.substr(start, end - start);
                start = end + 1;
                if (part == "..")
                    return false;
                if (part.empty() || part == ".")
                    continue;
                relative += relative.empty() ? part : '/' + part;
            }
            return true;
        }

        // An open file: a session of its own.
        class File : public StubService
        {
        public:
            File(Host& host, std::string path) : StubService("fs file"), m_host(host), m_path(std::move(path)) {}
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
                        {
                            static std::atomic<uint32_t> reports{ 0 }; // the program may ask again for ever
                            if (reports++ < 8)
                                Kernel::Log(
                                    "the game file could not be read at %llX (%llu bytes): is its drive still there?",
                                    static_cast<unsigned long long>(offset), static_cast<unsigned long long>(read));
                            read = 0;
                        }
                    }
                    else
                        read = m_host.save.Read(m_path, offset, ipc.Base() + address, uint32_t(size));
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
                    const uint32_t written = m_host.save.Write(m_path, offset, ipc.Base() + address, size);
                    ipc.Reply(written == size ? Success : NotFound, { written }, { ipc.Word(5), address });
                    break;
                }
                case 0x0804: // GetSize -> size
                {
                    const uint64_t size = m_romFs ? m_host.title->RomFsSize() : m_host.save.Size(m_path);
                    ipc.Reply(Success, { uint32_t(size), uint32_t(size >> 32) });
                    break;
                }
                case 0x0805: // SetSize(size)
                    ipc.Reply(!m_romFs && m_host.save.Resize(m_path, ipc.Double(1)) ? Success : Unsupported);
                    break;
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
            std::string m_path;
            bool m_romFs = false;
        };

        // An open directory of the save data.
        class Directory : public StubService
        {
        public:
            explicit Directory(std::vector<SaveData::Entry> entries)
                : StubService("fs directory"), m_entries(std::move(entries))
            {}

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
                        const SaveData::Entry& from = m_entries[m_next];
                        for (size_t i = 0; i < from.name.size() && i < 0x105; i++)
                            entry[i * 2] = uint8_t(from.name[i]);
                        entry[0x21C] = from.folder ? 1 : 0;
                        memcpy(entry + 0x220, &from.size, 8);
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
            std::vector<SaveData::Entry> m_entries;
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
                case 0x080E: // CloseArchive
                    ipc.Reply(Success);
                    break;
                case 0x080D: // ControlArchive(archive, action, ...): 0 commits the save data
                    if (ipc.Word(3) == 0)
                    {
                        m_host.writingSaves++;
                        m_host.save.Commit(); // a failure is in the log: the program has no answer to it but to stop
                        m_host.writingSaves--;
                    }
                    ipc.Reply(Success, {}, { ipc.Word(6), ipc.Word(7) });
                    break;
                case 0x0863: // GetPriority
                case 0x0817: // IsSdmcDetected
                case 0x0818: // IsSdmcWritable
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x084C: // FormatSaveData: an empty folder
                    m_host.save.Format();
                    ipc.Reply(Success);
                    break;
                case 0x080C: // OpenArchive(id, path type, path size, -, path) -> archive
                {
                    const uint32_t id = ipc.Word(1);
                    if (id != SelfNcch && id != SaveArchive)
                    {
                        Kernel::Log("fs:USER: archive 0x%X is not there", id);
                        ipc.Reply(NotFound);
                        break;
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
                    std::string path;
                    const bool there =
                        SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(7)), path);
                    ipc.Reply(there && m_host.save.Remove(path) ? Success : NotFound);
                    break;
                }
                case 0x0808: // CreateFile(-, archive, path type, path size, attributes, size, -, path)
                {
                    std::string path;
                    if (!SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(10)), path))
                        ipc.Reply(NotFound);
                    else
                        ipc.Reply(m_host.save.Create(path, ipc.Double(7)) ? Success : Exists);
                    break;
                }
                case 0x0809: // CreateDirectory(-, archive, path type, path size, attributes, -, path)
                {
                    std::string path;
                    const bool there =
                        SavePath(ipc.Double(2), ReadPath(ipc, ipc.Word(4), ipc.Word(5), ipc.Word(8)), path);
                    ipc.Reply(there && m_host.save.CreateFolder(path) ? Success : Exists);
                    break;
                }
                case 0x080B: // OpenDirectory(archive, path type, path size, -, path) -> directory
                {
                    std::string path;
                    if (!SavePath(ipc.Double(1), ReadPath(ipc, ipc.Word(3), ipc.Word(4), ipc.Word(6)), path) ||
                        !m_host.save.IsFolder(path))
                    {
                        ipc.Reply(NotFound);
                        break;
                    }
                    auto session = std::make_shared<Session>();
                    session->service = std::make_shared<Directory>(m_host.save.List(path));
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

            bool SavePath(uint64_t archive, const Path& path, std::string& relative) const
            {
                const auto it = m_archives.find(archive);
                return it != m_archives.end() && it->second == SaveArchive && Relative(path, relative);
            }

            void Open(Kernel& kernel, Ipc& ipc, uint32_t archive, const Path&, const Path& file, uint32_t flags)
            {
                std::shared_ptr<Service> opened;
                if (archive == SelfNcch && file.type == 2 && file.bytes.size() >= 4 && file.bytes[0] == 0 &&
                    m_host.title->RomFsSize() != 0) // the binary path's first word: 0, the RomFS
                    opened = std::make_shared<File>(m_host);
                else if (std::string path; archive == SaveArchive && Relative(file, path))
                {
                    if ((flags & 4) != 0) // made when it is not there
                        m_host.save.Create(path, 0);
                    if (m_host.save.IsFile(path))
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
