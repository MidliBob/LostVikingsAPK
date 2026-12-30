package org.lostvikings.port;

import android.content.Intent;
import android.os.Bundle;
import android.system.Os;
import android.util.Log;
import android.view.KeyEvent;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Entry point of the Lost Vikings port. Prepares the private game directory
 * (shipped assets copied there, the user's DATA.DAT, TMPDIR) before SDL starts.
 */
public class GameActivity extends SDLActivity {
    private static final String TAG = "LostVikingsPort";
    public static final String EXTRA_LOAD_SAVE = "org.lostvikings.port.LOAD_SAVE";
    public static final String SAVE_FILE = "v2_android_save.state";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        boolean loadSave = getIntent() != null && getIntent().getBooleanExtra(EXTRA_LOAD_SAVE, false);
        File saveFile = new File(new File(getFilesDir(), "game"), SAVE_FILE);
        try {
            if (loadSave && saveFile.isFile()) {
                // The port reads V2_LOAD_STATE before the game thread starts and loads the snapshot.
                Os.setenv("V2_LOAD_STATE", saveFile.getAbsolutePath(), true);
                Log.i(TAG, "Loading saved state: " + saveFile.getAbsolutePath());
            } else {
                Os.unsetenv("V2_LOAD_STATE");
                if (loadSave) {
                    Log.w(TAG, "Saved state is missing, starting a new game: " + saveFile.getAbsolutePath());
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Cannot set V2_LOAD_STATE", e);
        }
        prepareGameDir();
        super.onCreate(savedInstanceState);
    }

    @Override
    protected void onPause() {
        // Home, an incoming call, the launcher's pause screen: the game freezes on every way out.
        GameNative.pauseGame();
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        GameNative.resumeGame();
    }

    @Override
    protected void onDestroy() {
        // A destroyed Activity must not leave the game/presenter threads parked.
        GameNative.exitGame();
        super.onDestroy();
        // SDL's native main runs once per process: never let Android reuse this cached process
        // for a new launch after the game has ended (a fresh process loads a saved state cleanly).
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    /**
     * SDLSurface.onKey() consumes KEYCODE_BACK as an SDL key before the Activity sees it, so the system
     * back button is caught here: freeze the game and show the launcher's pause screen over it in the
     * same task. GameActivity stays alive below LauncherActivity; "Continue" reveals and resumes it.
     */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled() && !isFinishing()) {
                pauseAndShowLauncher();
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void onBackPressed() {
        if (isFinishing()) {
            super.onBackPressed();
            return;
        }
        pauseAndShowLauncher();
    }

    private void pauseAndShowLauncher() {
        GameNative.pauseGame();
        Intent intent = new Intent(this, LauncherActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        intent.putExtra(LauncherActivity.EXTRA_GAME_PAUSED, true);
        startActivity(intent);
    }

    private void prepareGameDir() {
        File gameDir = new File(getFilesDir(), "game");
        try {
            if (!gameDir.isDirectory() && !gameDir.mkdirs()) {
                Log.w(TAG, "Failed to create game dir: " + gameDir.getAbsolutePath());
            }

            // Static binaries: always refreshed from assets (when present).
            copyAsset("game/ds_static.bin", new File(gameDir, "ds_static.bin"), true);
            copyAsset("game/exe_static.bin", new File(gameDir, "exe_static.bin"), true);

            // User-touched files: copied only when absent.
            copyAsset("game/vikings_keymap.cfg", new File(gameDir, "vikings_keymap.cfg"), false);
            copyAsset("game/v2_options.cfg", new File(gameDir, "v2_options.cfg"), false);
            copyAsset("game/DATA.DAT", new File(gameDir, "DATA.DAT"), false);

            File dataDat = new File(gameDir, "DATA.DAT");
            if (!dataDat.isFile()) {
                Log.w(TAG, "DATA.DAT is missing: the game will not start without it. "
                        + "Put your DATA.DAT into app/src/main/assets/game/ and rebuild.");
                Toast.makeText(this, "DATA.DAT missing - the game needs it to start",
                        Toast.LENGTH_SHORT).show();
            }

            // TMPDIR for the port's dumps; the engine locates filesDir/game itself
            // through SDL_AndroidGetInternalStoragePath() before its first open.
            Os.setenv("TMPDIR", getCacheDir().getAbsolutePath(), true);
        } catch (Exception e) {
            Log.e(TAG, "prepareGameDir failed", e);
        }
    }

    /**
     * Copy one asset into the game dir. Missing assets are logged and skipped.
     * With overwrite=true the target is always replaced; otherwise only when absent.
     */
    private void copyAsset(String assetName, File target, boolean overwrite) {
        if (!overwrite && target.isFile()) {
            return;
        }
        try (InputStream in = getAssets().open(assetName);
             OutputStream out = new FileOutputStream(target)) {
            byte[] buffer = new byte[16384];
            int read;
            while ((read = in.read(buffer)) > 0) {
                out.write(buffer, 0, read);
            }
        } catch (IOException e) {
            Log.i(TAG, "Asset not copied: " + assetName + " (" + e.getMessage() + ")");
        }
    }
}
