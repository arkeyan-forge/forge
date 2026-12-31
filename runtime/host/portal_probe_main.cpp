// --portal-probe (docs/runtime/host/portal_probe.md): "Test the portal" in the launcher, run by the game of any console.
#include "host/portal.h"
#include "host/portal_backend.h"
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

int PortalProbeMain()
{
    std::vector<PortalProbe> portals;
    std::pair<const char*, std::string> transports[] = { { "hid", ProbeHidPortals(portals) },
        { "usb", ProbeUsbPortals(portals) } };
    for (const auto& [kind, error] : transports)
    {
        if (!error.empty())
            printf("{\"transport\":\"%s\",\"available\":false,\"status\":%s}\n", kind,
                PortalJsonString("error: " + error).c_str());
    }
    const std::vector<std::string> notes = ProbeNotes();
    for (const std::string& note : notes)
        printf("{\"note\":%s}\n", PortalJsonString(note).c_str());
    // For a person: one block on stderr. For the launcher: the JSON lines on stdout.
    fprintf(stderr, "portal probe: %zu portal(s) found\n", portals.size());
    for (const std::string& note : notes)
        fprintf(stderr, "  %s\n", note.c_str());
    for (const auto& [kind, error] : transports)
    {
        if (!error.empty())
            fprintf(stderr, "  %s: unavailable (%s)\n", kind, error.c_str());
    }
    for (const PortalProbe& probe : portals)
    {
        fprintf(stderr, "  %s %04x:%04x \"%s\": %s%s%s\n", probe.kind, probe.vendor, probe.product, probe.name.c_str(),
            probe.opened ? "opened" : "not opened", probe.details.empty() ? "" : ", ", probe.details.c_str());
        if (!probe.id.empty())
            fprintf(stderr, "    model: %s %s; Spyro's Adventure: %s%s%s%s\n", probe.id.c_str(), probe.model.c_str(),
                probe.verdict.c_str(), probe.verdictReason.empty() ? "" : " (", probe.verdictReason.c_str(),
                probe.verdictReason.empty() ? "" : ")");
        for (const auto& [method, result] : probe.methods)
            fprintf(stderr, "    %-14s %s\n", method.c_str(), result.c_str());
        fprintf(stderr, "    => %s%s\n", probe.status.c_str(),
            probe.write.empty() ? "" : (", the game writes with " + probe.write).c_str());
    }
    fflush(stderr);

    for (const PortalProbe& probe : portals)
    {
        std::string extra;
        if (!probe.methods.empty())
        {
            extra = ",\"write\":" + PortalJsonString(probe.write) + ",\"methods\":{";
            for (size_t i = 0; i < probe.methods.size(); i++)
                extra += (i > 0 ? "," : "") + PortalJsonString(probe.methods[i].first) + ":" +
                         PortalJsonString(probe.methods[i].second);
            extra += "}";
        }
        if (!probe.details.empty())
            extra += ",\"details\":" + PortalJsonString(probe.details);
        if (!probe.id.empty())
            extra += ",\"id\":" + PortalJsonString(probe.id) + ",\"model\":" + PortalJsonString(probe.model) +
                     ",\"verdict\":" + PortalJsonString(probe.verdict) +
                     ",\"verdict_reason\":" + PortalJsonString(probe.verdictReason);
        printf("{\"kind\":\"%s\",\"vid\":\"%04x\",\"pid\":\"%04x\",\"product\":%s,\"opened\":%s,\"status\":%s%s}\n",
            probe.kind, probe.vendor, probe.product, PortalJsonString(probe.name).c_str(),
            probe.opened ? "true" : "false", PortalJsonString(probe.status).c_str(), extra.c_str());
    }
    printf("{\"done\":true,\"count\":%zu}\n", portals.size());
    fflush(stdout);
    return 0;
}
