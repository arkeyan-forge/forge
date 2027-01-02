#pragma once

// The Java side of an Android game: there is no Java here, the host answers the methods the game's native code calls.
#include "guest.h"
#include <functional>
#include <string>

namespace android::jni
{
    // Addresses of the guest's JavaVM and JNIEnv (one for every thread).
    uint32_t VirtualMachine();
    uint32_t Environment();

    // References the guest holds: 0 is null.
    uint32_t Class(const std::string& name); // as FindClass gives it: "com/example/Name"
    uint32_t NewObject(const std::string& className);
    uint32_t NewString(const std::string& text);
    uint32_t NewBuffer(uint32_t address, uint32_t size); // a direct ByteBuffer
    std::string StringOf(uint32_t object);
    uint32_t ClassOf(uint32_t object); // its class, as FindClass gives it

    // Answers "class.method(signature)result", or "*.method(...)...": the object it is called on (a class for a static
    // method) and its arguments. A float comes back as its bits. A method without an answer is logged once and gives 0.
    using Method = std::function<uint64_t(uint32_t object, VarArgs& arguments)>;
    void Answer(const std::string& method, Method answer);

    // The guest function a native method was registered with (RegisterNatives), by "class.method(signature)result";
    // 0 if none was.
    uint32_t Native(const std::string& method);

    // android.content.SharedPreferences and its Editor, one file for each name in the guest's `folder`
    // ("/data/data/<package>/shared_prefs"), written at each commit. ForgetPreferences drops what was read.
    void AnswerPreferences(const std::string& folder);
    void ForgetPreferences();
}
