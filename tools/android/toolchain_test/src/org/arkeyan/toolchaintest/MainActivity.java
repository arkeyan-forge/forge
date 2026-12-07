package org.arkeyan.toolchaintest;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Runs the Android toolchain from the app's native library folder, as the launcher will, and shows the result. */
public class MainActivity extends Activity
{
    static final String TAG = "ArkeyanToolchainTest";
    TextView text;
    final StringBuilder report = new StringBuilder();
    int failures = 0;

    @Override protected void onCreate(Bundle state)
    {
        super.onCreate(state);
        text = new TextView(this);
        text.setTextIsSelectable(true);
        text.setPadding(24, 24, 24, 24);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(text);
        setContentView(scroll);
        new Thread(this::runAll).start();
    }

    void line(String s)
    {
        Log.i(TAG, s);
        report.append(s).append('\n');
        runOnUiThread(() -> text.setText(report.toString()));
    }

    static class Result
    {
        int exit;
        String output;
        long ms;
    }

    Result run(File cwd, String... args) throws Exception
    {
        long start = System.nanoTime();
        Process p = new ProcessBuilder(args).directory(cwd).redirectErrorStream(true).start();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (InputStream in = p.getInputStream())
        {
            byte[] buf = new byte[8192];
            for (int n; (n = in.read(buf)) > 0;)
                out.write(buf, 0, n);
        }
        if (!p.waitFor(30, TimeUnit.MINUTES))
            p.destroyForcibly();
        Result r = new Result();
        r.exit = p.exitValue();
        r.output = out.toString("UTF-8").trim();
        r.ms = (System.nanoTime() - start) / 1000000;
        return r;
    }

    void check(String name, Result r, boolean ok)
    {
        line((ok ? "PASS " : "FAIL ") + name + " (exit " + r.exit + ", " + r.ms + " ms)");
        if (!ok || r.output.length() < 400)
            for (String l : r.output.split("\n"))
                if (!l.isEmpty())
                    line("    " + l);
        if (!ok)
            failures++;
    }

    void extractKit(File dest) throws IOException
    {
        File stamp = new File(dest, ".extracted-" + Build.TIME);
        if (stamp.exists())
            return;
        deleteTree(dest);
        try (ZipInputStream zip = new ZipInputStream(getAssets().open("kit.zip")))
        {
            byte[] buf = new byte[65536];
            for (ZipEntry e; (e = zip.getNextEntry()) != null;)
            {
                String name = e.getName();
                int slash = name.indexOf('/');
                File f = new File(dest, slash < 0 ? name : name.substring(slash + 1));
                if (!f.getCanonicalPath().startsWith(dest.getCanonicalPath()))
                    throw new IOException("bad entry " + name);
                if (e.isDirectory())
                {
                    f.mkdirs();
                    continue;
                }
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f))
                {
                    for (int n; (n = zip.read(buf)) > 0;)
                        o.write(buf, 0, n);
                }
            }
        }
        stamp.createNewFile();
    }

    static void deleteTree(File f)
    {
        File[] children = f.listFiles();
        if (children != null)
            for (File c : children)
                deleteTree(c);
        f.delete();
    }

    void write(File f, String s) throws IOException
    {
        try (OutputStream o = new FileOutputStream(f))
        {
            o.write(s.getBytes("UTF-8"));
        }
    }

    void runAll()
    {
        try
        {
            line("device: " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + " (API " +
                 Build.VERSION.SDK_INT + "), " + Arrays.toString(Build.SUPPORTED_ABIS));
            line("cores: " + Runtime.getRuntime().availableProcessors());
            String lib = getApplicationInfo().nativeLibraryDir;
            File work = new File(getFilesDir(), "work");
            File kit = new File(getFilesDir(), "kit");
            work.mkdirs();
            long start = System.nanoTime();
            extractKit(kit);
            line("kit ready (" + (System.nanoTime() - start) / 1000000 + " ms)");

            String clang = lib + "/libclang.so";
            String lld = lib + "/liblld-gnu-ld.so";
            Result r = run(work, clang, "--version");
            check("clang runs", r, r.exit == 0 && r.output.contains("clang version"));
            r = run(work, lld, "--version");
            check("lld runs as ld.lld", r, r.exit == 0 && r.output.contains("LLD"));

            write(new File(work, "hello.cpp"), HELLO);
            write(new File(work, "answer.cpp"), ANSWER);
            List<String> common = new ArrayList<>(Arrays.asList(
                clang, "--driver-mode=g++", "--target=aarch64-linux-android28", "--sysroot=" + kit + "/sysroot",
                "-resource-dir", kit + "/clang", "-fuse-ld=lld", "--ld-path=" + lld, "-O2", "-std=c++20"));

            List<String> args = new ArrayList<>(common);
            args.addAll(Arrays.asList("-c", "hello.cpp", "-o", "hello.o"));
            r = run(work, args.toArray(new String[0]));
            check("compile hello.cpp", r, r.exit == 0 && new File(work, "hello.o").length() > 0);

            args = new ArrayList<>(common);
            args.addAll(Arrays.asList("-static-libstdc++", "hello.o", "-o", "hello"));
            r = run(work, args.toArray(new String[0]));
            check("link an executable", r, r.exit == 0 && new File(work, "hello").length() > 0);

            args = new ArrayList<>(common);
            args.addAll(Arrays.asList("-fPIC", "-shared", "-static-libstdc++", "answer.cpp", "-o", "libanswer.so"));
            r = run(work, args.toArray(new String[0]));
            check("compile and link a shared library", r, r.exit == 0 && new File(work, "libanswer.so").length() > 0);

            // What Android forbids an app (targetSdk 29+): running a file of its own data folder.
            try
            {
                r = run(work, new File(work, "hello").getPath());
                line("INFO running a program from the data folder was allowed (exit " + r.exit + ")");
            }
            catch (IOException e)
            {
                line("INFO running a program from the data folder is refused, as expected");
            }

            r = run(work, lib + "/libarkeyan-builder.so");
            check("Arkeyan-Builder runs", r, r.exit == 2);
            r = run(work, lib + "/libxenonrecomp.so");
            check("XenonRecomp runs", r, r.exit != 126 && r.exit != 127 && r.exit < 128);
        }
        catch (Exception e)
        {
            failures++;
            line("FAIL " + e);
        }
        line(failures == 0 ? "RESULT PASS" : "RESULT FAIL (" + failures + ")");
    }

    static final String HELLO = "#include <cstdio>\n#include <filesystem>\n#include <stdexcept>\n#include <string>\n"
                                + "#include <thread>\n#include <vector>\n"
                                + "int main() {\n"
                                + "    std::vector<std::thread> threads; int sum[4] = {};\n"
                                + "    for (int i = 0; i < 4; ++i) threads.emplace_back([&sum, i] { sum[i] = i * 10; });\n"
                                + "    for (auto& t : threads) t.join();\n"
                                + "    try { throw std::runtime_error(\"caught\"); }\n"
                                + "    catch (const std::exception& e) { std::printf(\"%s \", e.what()); }\n"
                                + "    std::string cwd = std::filesystem::current_path().string();\n"
                                + "    std::printf(\"hello ok %d %d\\n\", sum[0] + sum[1] + sum[2] + sum[3], !cwd.empty());\n"
                                + "    return 0;\n}\n";
    static final String ANSWER = "#include <string>\n"
                                 + "extern \"C\" int answer() { return static_cast<int>(std::to_string(42).size()) * 21; }\n";
}
