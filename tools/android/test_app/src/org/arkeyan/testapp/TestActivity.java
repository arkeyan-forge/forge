package org.arkeyan.testapp;

import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import org.libsdl.app.SDLActivity;

// Runs one test program in the app's process, where SDL's Java side is registered (the JVM runs SDL's JNI_OnLoad,
// linked into the program, when it loads it). The intent names the test ("test": lib<test>.so), its arguments ("args")
// and its environment ("env", NAME=value). Its output goes to files/out/<test>.txt, its exit code to
// files/out/<test>.status, and the process then exits: the C library writes out what stdout still holds
// (tools/android/runtime_test.sh waits for the process to end).
public class TestActivity extends SDLActivity {
    private String test() {
        String test = getIntent().getStringExtra("test");
        return test == null ? "" : test;
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { test() };
    }

    @Override
    protected String getMainFunction() {
        return "main";
    }

    @Override
    protected String[] getArguments() {
        String[] args = getIntent().getStringArrayExtra("args");
        return args == null ? new String[0] : args;
    }

    @Override
    protected void main() {
        File out = new File(getFilesDir(), "out");
        File work = new File(getFilesDir(), "work/" + test());
        out.mkdirs();
        work.mkdirs();
        int status = -1;
        try {
            Os.setenv("HOME", work.getPath(), true);
            Os.setenv("TMPDIR", work.getPath(), true);
            String[] env = getIntent().getStringArrayExtra("env");
            if (env != null) {
                for (String pair : env) {
                    int equals = pair.indexOf('=');
                    if (equals > 0)
                        Os.setenv(pair.substring(0, equals), pair.substring(equals + 1), true);
                }
            }
            FileDescriptor log = Os.open(new File(out, test() + ".txt").getPath(),
                OsConstants.O_WRONLY | OsConstants.O_CREAT | OsConstants.O_TRUNC, 0644);
            Os.dup2(log, 1);
            Os.dup2(log, 2);
            status = SDLActivity.nativeRunMain(getMainSharedObject(), getMainFunction(), getArguments());
        } catch (ErrnoException e) {
            Log.e("ArkeyanTests", "cannot set up " + test() + ": " + e);
        }
        try (FileOutputStream file = new FileOutputStream(new File(out, test() + ".status"))) {
            file.write(Integer.toString(status).getBytes());
        } catch (java.io.IOException e) {
            Log.e("ArkeyanTests", "cannot write the status of " + test() + ": " + e);
        }
        System.exit(0);
    }
}
