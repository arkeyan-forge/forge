package org.arkeyan.game;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.os.Build;
import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;

import java.io.File;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

import org.libsdl.app.SDLActivity;

// SDL's activity around the game, libgame.so (the runtime and the game code, SDL static in it). Arguments come from
// the intent's "arguments" string array (StartActivity passes its own intent's on). The launcher's run of the movie
// pass (Arkeyan-Builder's @run-game) adds "environment" (NAME=value items: ARKEYAN_ and SDL_ names, and RecompLauncher's
// RL_SESSION) and "exit_file", written when the game ends.
public class GameActivity extends SDLActivity {
    private String exitFile;

    @Override
    protected void onCreate(Bundle state) {
        String[] environment = getIntent().getStringArrayExtra("environment");
        if (environment != null) {
            for (String item : environment) {
                int equals = item.indexOf('=');
                if (equals <= 0 || !(item.startsWith("ARKEYAN_") || item.startsWith("SDL_") ||
                    item.startsWith("RL_SESSION=")))
                    continue;
                try {
                    Os.setenv(item.substring(0, equals), item.substring(equals + 1), true);
                } catch (ErrnoException ignored) {
                }
            }
        }
        setLastExit();
        exitFile = getIntent().getStringExtra("exit_file");
        super.onCreate(state); // loads libgame.so, which reads the environment from here on
    }

    // How the app's previous process ended, for the log's header (host/android_device.h, LastExitLine): a kill by
    // the system leaves no line of its own in the log.
    private void setLastExit() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R)
            return;
        ActivityManager manager = getSystemService(ActivityManager.class);
        List<ApplicationExitInfo> exits =
            manager == null ? null : manager.getHistoricalProcessExitReasons(getPackageName(), 0, 1);
        if (exits == null || exits.isEmpty())
            return;
        ApplicationExitInfo exit = exits.get(0);
        String time = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.ROOT).format(new Date(exit.getTimestamp()));
        String description = exit.getDescription() == null ? "" : exit.getDescription();
        try {
            Os.setenv("ARKEYAN_LAST_EXIT", exit.getReason() + ";" + exit.getStatus() + ";" + exit.getPss() + ";" +
                exit.getRss() + ";" + time + ";" + description, true);
        } catch (ErrnoException ignored) {
        }
    }

    // SDL is linked into libgame.so, the APK's only library: SDL's default would look for libSDL3.so and libmain.so.
    @Override
    protected String[] getLibraries() {
        return new String[] { "game" };
    }

    @Override
    protected String[] getArguments() {
        String[] arguments = getIntent().getStringArrayExtra("arguments");
        return arguments == null ? new String[0] : arguments;
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (exitFile != null) {
            try {
                new File(exitFile).createNewFile();
            } catch (IOException ignored) {
            }
        }
    }
}
