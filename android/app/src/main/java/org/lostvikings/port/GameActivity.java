package org.lostvikings.port;

import android.os.Bundle;
import android.system.Os;
import android.util.Log;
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

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prepareGameDir();
        super.onCreate(savedInstanceState);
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
