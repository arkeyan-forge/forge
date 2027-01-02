package org.arkeyan.game;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

// The game's entry: its data (settings, saves, the copied game files, the log) is in the Arkeyan folder of the shared
// storage, beside the launcher's, so the game first needs access to it: "All files access" from Android 11, the
// storage permission before. Then GameActivity starts with this intent's extras.
public class StartActivity extends Activity {
    private static final int REQUEST = 1;
    private boolean asked;
    private boolean started;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (hasAccess()) {
            startGame();
            return;
        }
        ask();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (asked && hasAccess())
            startGame();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (hasAccess())
            startGame();
        else
            explain();
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        if (hasAccess())
            startGame();
        else
            explain();
    }

    private boolean hasAccess() {
        if (Build.VERSION.SDK_INT >= 30)
            return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void ask() {
        asked = true;
        if (Build.VERSION.SDK_INT >= 30) {
            Intent settings = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:" + getPackageName()));
            try {
                startActivityForResult(settings, REQUEST);
            } catch (RuntimeException noSuchPage) {
                startActivityForResult(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION), REQUEST);
            }
        } else {
            requestPermissions(new String[] { Manifest.permission.WRITE_EXTERNAL_STORAGE }, REQUEST);
        }
    }

    private void explain() {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setPadding(48, 48, 48, 48);
        TextView text = new TextView(this);
        text.setText("The game keeps its settings, saves and game files in the Arkeyan folder of this device's "
            + "storage, beside Arkeyan Launcher. Allow it to manage all files to play.");
        text.setTextSize(18);
        text.setGravity(Gravity.CENTER);
        Button allow = new Button(this);
        allow.setText("Allow");
        allow.setOnClickListener(view -> ask());
        layout.addView(text);
        layout.addView(allow);
        setContentView(layout);
    }

    private void startGame() {
        if (started)
            return;
        started = true;
        Intent game = new Intent(this, GameActivity.class);
        if (getIntent().getExtras() != null)
            game.putExtras(getIntent().getExtras());
        startActivity(game);
        finish();
    }
}
