#pragma once

// Mono's ahead-of-time compiler, run from a Unity game's own translated libmono.so: the kit compiles each of the game's
// C# assemblies with it into ARM assembly, which is then assembled and translated with the libraries.
namespace android::monoaot
{
    // With ARKEYAN_MONO_AOT=<assembly>: compiles /mono/lib/mono/2.0/<assembly> of the storage folder into
    // /aot/<assembly>.s, then ends the program with Mono's result. Called once the libraries are up and Mono's signals
    // reach it; nothing otherwise.
    void RunIfAsked();

    // ARKEYAN_MONO_AOT is set: the program only compiles, from the game's first hook on.
    bool Asked();
}
