#pragma once

// What each Android game's own code (games/<id>/) gives the host.
namespace android::game
{
    extern const char* const Id; // games/<id>/
    extern const char* const Title; // the window's
    extern const char* const Package; // "com.example.game"
    extern const char* const ActivityClass; // "com/example/GameActivity"
    // Before JNI_OnLoad: the answers to the game's Java methods (jni.h).
    void Prepare();
}
