// Sockets (nsysnet) and HTTP (nlibcurl) of a console without a connection: nothing is opened, nothing waits. The game
// asks nn_ac first, so these are only reached when it does not believe the answer.
#include "wiiu/guest.h"
#include <cstdio>
#include <cstdlib>

namespace
{
    using wiiu::Arg;

    constexpr uint32_t Failed = ~0u;
    constexpr uint32_t Unreachable = 0x1E; // SO_ENETUNREACH
    constexpr uint32_t UnknownName = 8;     // EAI_NONAME
    constexpr uint32_t CouldNotConnect = 7; // CURLE_COULDNT_CONNECT

    uint32_t GuestText(uint32_t capacity) { return g_memory.SystemAlloc(capacity); }

    // The parts of a dotted address as the BSD library reads them: decimal, 0 octal, 0x hexadecimal; the last one fills
    // the bytes left.
    bool ParseAddress(const char* text, uint32_t& address)
    {
        uint32_t parts[4], count = 0;
        for (;;)
        {
            char* end = nullptr;
            if (*text < '0' || *text > '9' || count == 4)
                return false;
            const unsigned long long value = strtoull(text, &end, 0);
            if (value > UINT32_MAX)
                return false;
            parts[count++] = uint32_t(value);
            text = end + 1;
            if (*end != '.')
            {
                if (*end != 0 && *end != ' ' && *end != '\n')
                    return false;
                break;
            }
        }
        address = parts[count - 1];
        if (count > 1 && address >> (8 * (5 - count)) != 0)
            return false;
        for (uint32_t i = 0; i + 1 < count; i++)
        {
            if (parts[i] > 255)
                return false;
            address |= parts[i] << (24 - 8 * i);
        }
        return true;
    }
}

WIIU_EXPORT(socket_lib_init) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(socket_lib_finish) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(set_resolver_allocator) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(socketlasterr) { wiiu::Return(ctx, Unreachable); }
WIIU_EXPORT(socket) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(socketclose) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(accept) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(bind) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(connect) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(listen) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(recv) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(recvfrom) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(send) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(sendto) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(select) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(getsockopt) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(setsockopt) { wiiu::Return(ctx, Failed); }
WIIU_EXPORT(gethostbyname) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(freeaddrinfo) {}

WIIU_EXPORT(getaddrinfo) // (name, service, hints, results)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 3), 0);
    wiiu::Return(ctx, UnknownName);
}

// The console is big-endian, as the network.
WIIU_EXPORT(htons) { wiiu::Return(ctx, uint16_t(Arg(ctx, base, 0))); }
WIIU_EXPORT(ntohs) { wiiu::Return(ctx, uint16_t(Arg(ctx, base, 0))); }
WIIU_EXPORT(ntohl) { wiiu::Return(ctx, Arg(ctx, base, 0)); }

WIIU_EXPORT(inet_aton)
{
    uint32_t address = 0;
    const bool valid = ParseAddress(static_cast<const char*>(g_memory.Translate(Arg(ctx, base, 0))), address);
    if (valid)
        g_memory.Write<uint32_t>(Arg(ctx, base, 1), address);
    wiiu::Return(ctx, valid);
}

WIIU_EXPORT(inet_ntoa)
{
    static const uint32_t text = GuestText(16); // one buffer for all, as in the library
    const uint32_t address = Arg(ctx, base, 0);
    snprintf(static_cast<char*>(g_memory.Translate(text)), 16, "%u.%u.%u.%u", address >> 24, address >> 16 & 255,
        address >> 8 & 255, address & 255);
    wiiu::Return(ctx, text);
}

WIIU_EXPORT(NSSLInit) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(NSSLFinish) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(NSSLCreateContext) { wiiu::Return(ctx, 1); }
WIIU_EXPORT(NSSLDestroyContext) { wiiu::Return(ctx, 0); }

WIIU_EXPORT(NSSLAddServerPKIGroups) // (context, groups, how many added, how many failed)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 2), 0);
    g_memory.Write<uint32_t>(Arg(ctx, base, 3), 0);
    wiiu::Return(ctx, 0);
}

// A transfer ends at its first curl_multi_perform, without a message: the game then reports its own error for it.
WIIU_EXPORT(curl_global_init_mem) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_global_cleanup) {}
WIIU_EXPORT(curl_version_info) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_easy_init) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_easy_cleanup) {}
WIIU_EXPORT(curl_easy_setopt) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_easy_getinfo) { wiiu::Return(ctx, CouldNotConnect); }
WIIU_EXPORT(curl_multi_init) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_multi_cleanup) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_multi_add_handle) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_multi_remove_handle) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_slist_append) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(curl_slist_free_all) {}

WIIU_EXPORT(curl_multi_perform) // (transfers, how many still run)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 1), 0);
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(curl_multi_info_read) // (transfers, messages left)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 1), 0);
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(curl_easy_strerror)
{
    static const uint32_t text = [] {
        const uint32_t at = GuestText(32);
        snprintf(static_cast<char*>(g_memory.Translate(at)), 32, "no connection");
        return at;
    }();
    wiiu::Return(ctx, text);
}
