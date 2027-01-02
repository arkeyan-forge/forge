package org.arkeyan.displaycheck;

import org.libsdl.app.SDLActivity;

// SDL's activity with the runtime linked in one library (SDL is static in it). The intent's "seconds" extra goes to the
// check as its argument (tools/android/runtime_test.sh).
public class DisplayCheckActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "displaycheck" };
    }

    @Override
    protected String[] getArguments() {
        String seconds = getIntent().getStringExtra("seconds");
        return seconds == null ? new String[0] : new String[] { seconds };
    }
}
