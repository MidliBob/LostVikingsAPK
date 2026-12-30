package org.lostvikings.port;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.text.format.Formatter;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Стартовый экран порта: показывает статус DATA.DAT, запускает игру
 * и импортирует DATA.DAT через SAF (без разрешений на хранилище).
 */
public class LauncherActivity extends Activity {
    private static final String TAG = "LostVikingsPort";
    private static final int REQ_IMPORT = 1;
    private static final String DATA_NAME = "DATA.DAT";

    private TextView statusView;
    private Button playButton;
    private Button importButton;
    private boolean importing;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(buildUi());
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!importing) {
            refreshStatus();
        }
    }

    /** Программная разметка: скролл + вертикальная колонка на тёмном фоне. */
    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(0xFF121417);

        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(dp(24), dp(24), dp(24), dp(24));

        TextView title = new TextView(this);
        title.setText(R.string.app_name);
        title.setTextSize(32f);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        title.setTextColor(0xFFF2F2F2);
        column.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText(R.string.launcher_subtitle);
        subtitle.setTextSize(15f);
        subtitle.setTextColor(0xFF9AA0A6);
        LinearLayout.LayoutParams subParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        subParams.topMargin = dp(4);
        subtitle.setLayoutParams(subParams);
        column.addView(subtitle);

        statusView = new TextView(this);
        statusView.setTextSize(15f);
        statusView.setTextColor(0xFFCFD8DC);
        LinearLayout.LayoutParams statusParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = dp(20);
        statusParams.bottomMargin = dp(20);
        statusView.setLayoutParams(statusParams);
        column.addView(statusView);

        LinearLayout buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.HORIZONTAL);

        playButton = new Button(this);
        playButton.setText(R.string.play_button);
        playButton.setMinHeight(dp(56));
        playButton.setTextSize(16f);
        playButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                onPlayClicked();
            }
        });
        buttons.addView(playButton, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        importButton = new Button(this);
        importButton.setText(R.string.import_button);
        importButton.setMinHeight(dp(56));
        importButton.setTextSize(16f);
        LinearLayout.LayoutParams importParams =
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        importParams.leftMargin = dp(12);
        buttons.addView(importButton, importParams);

        importButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                startImport();
            }
        });

        column.addView(buttons);
        scroll.addView(column);
        return scroll;
    }

    /** Обновляет статус DATA.DAT и доступность кнопки «Играть». */
    private void refreshStatus() {
        File data = new File(getFilesDir(), "game/" + DATA_NAME);
        if (data.isFile()) {
            statusView.setText(getString(R.string.status_found,
                    Formatter.formatShortFileSize(this, data.length())));
            playButton.setEnabled(true);
        } else if (assetDataExists()) {
            statusView.setText(R.string.status_asset);
            playButton.setEnabled(true);
        } else {
            statusView.setText(R.string.status_missing);
            playButton.setEnabled(false);
        }
    }

    /** Есть ли DATA.DAT внутри APK (без него игра не запустится). */
    private boolean assetDataExists() {
        try {
            String[] entries = getAssets().list("game");
            if (entries != null) {
                for (String name : entries) {
                    if (DATA_NAME.equals(name)) {
                        return true;
                    }
                }
            }
        } catch (IOException e) {
            Log.i(TAG, "Asset check failed: " + e.getMessage());
        }
        return false;
    }

    private void onPlayClicked() {
        if (dataAvailable()) {
            startActivity(new Intent(this, GameActivity.class));
        } else {
            // Кнопка при отсутствии данных disabled; это страховка.
            Toast.makeText(this, R.string.toast_missing, Toast.LENGTH_SHORT).show();
        }
    }

    private boolean dataAvailable() {
        return new File(getFilesDir(), "game/" + DATA_NAME).isFile() || assetDataExists();
    }

    /** Выбор файла через SAF; разрешения на хранилище не нужны. */
    private void startImport() {
        if (importing) {
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, REQ_IMPORT);
        } catch (ActivityNotFoundException e) {
            Log.e(TAG, "No file picker available", e);
            Toast.makeText(this, R.string.import_no_support, Toast.LENGTH_SHORT).show();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_IMPORT && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                importInBackground(uri);
            }
        }
    }

    /** Копирование DATA.DAT в фоновом потоке; UI обновляется через runOnUiThread. */
    private void importInBackground(final Uri uri) {
        importing = true;
        playButton.setEnabled(false);
        importButton.setEnabled(false);

        new Thread(new Runnable() {
            @Override
            public void run() {
                long copiedSize;
                String copyError;
                try {
                    copiedSize = copyToGameDir(uri);
                    copyError = null;
                } catch (Exception e) {
                    Log.e(TAG, "Import failed", e);
                    copiedSize = -1;
                    copyError = e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName();
                }
                final long importedSize = copiedSize;
                final String importedError = copyError;
                runOnUiThread(new Runnable() {
                    @Override
                    public void run() {
                        importing = false;
                        playButton.setEnabled(true);
                        importButton.setEnabled(true);
                        if (isFinishing() || isDestroyed()) {
                            return;
                        }
                        if (importedError == null) {
                            Toast.makeText(LauncherActivity.this,
                                    getString(R.string.import_success,
                                            Formatter.formatShortFileSize(
                                                    LauncherActivity.this, importedSize)),
                                    Toast.LENGTH_SHORT).show();
                        } else {
                            Toast.makeText(LauncherActivity.this,
                                    getString(R.string.import_error, importedError),
                                    Toast.LENGTH_SHORT).show();
                        }
                        refreshStatus();
                    }
                });
            }
        }).start();
    }

    /**
     * Атомарный импорт: пишем во временный файл рядом с целевым, затем renameTo.
     * При неудаче целевой DATA.DAT не трогается, временный файл удаляется.
     */
    private long copyToGameDir(Uri uri) throws IOException {
        File gameDir = new File(getFilesDir(), "game");
        if (!gameDir.isDirectory() && !gameDir.mkdirs()) {
            throw new IOException("Cannot create game dir");
        }
        File target = new File(gameDir, DATA_NAME);
        File tmp = new File(gameDir, DATA_NAME + ".import.tmp");
        long size = 0;
        try {
            InputStream in = getContentResolver().openInputStream(uri);
            if (in == null) {
                throw new IOException("Cannot open the selected file");
            }
            try {
                OutputStream out = new FileOutputStream(tmp);
                try {
                    byte[] buffer = new byte[16384];
                    int read;
                    while ((read = in.read(buffer)) > 0) {
                        out.write(buffer, 0, read);
                        size += read;
                    }
                    out.flush();
                } finally {
                    out.close();
                }
            } finally {
                in.close();
            }
            if (size <= 0) {
                throw new IOException("The selected file is empty");
            }
            if (!tmp.renameTo(target)) {
                // Целевой файл существует: удаляем и повторяем переименование.
                if (!target.delete() || !tmp.renameTo(target)) {
                    throw new IOException("Cannot replace DATA.DAT");
                }
            }
            return size;
        } finally {
            if (tmp.exists()) {
                // При успехе tmp уже переименован; здесь он остаётся только при ошибке.
                if (!tmp.delete()) {
                    Log.w(TAG, "Failed to remove temp file: " + tmp.getAbsolutePath());
                }
            }
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}