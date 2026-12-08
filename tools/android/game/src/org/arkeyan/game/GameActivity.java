package org.arkeyan.game;

import org.libsdl.app.SDLActivity;

// SDL's activity around the game, libgame.so (the runtime and the game code, SDL static in it). Arguments come from
// the intent's "arguments" string array (StartActivity passes its own intent's on).
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "game" };
    }

    @Override
    protected String[] getArguments() {
        String[] arguments = getIntent().getStringArrayExtra("arguments");
        return arguments == null ? new String[0] : arguments;
    }
}
