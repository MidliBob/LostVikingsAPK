package org.lostvikings.port;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.format.Formatter;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

/**
 * Стартовый экран порта: показывает статус DATA.DAT, запускает игру,
 * импортирует DATA.DAT через SAF (без разрешений на хранилище) и хранит
 * настройку масштаба сенсорного управления.
 */
public class LauncherActivity extends Activity {
    private static final String TAG = "LostVikingsPort";
    public static final String EXTRA_GAME_PAUSED = "org.lostvikings.port.GAME_PAUSED";
    private static final int REQ_IMPORT = 1;
    private static final String DATA_NAME = "DATA.DAT";
    private static final String TOUCH_SCALE_NAME = "touch_scale.cfg";
    private static final float TOUCH_SCALE_MIN = 0.75f;
    private static final float TOUCH_SCALE_MAX = 2.0f;
    private static final float TOUCH_SCALE_STEP = 0.05f;
    private static final float TOUCH_SCALE_DEFAULT = 1.0f;

    private TextView statusView;
    private Button playButton;
    private Button importButton;
    private Button continueButton;
    private Button saveButton;
    private Button exitButton;
    private TextView pauseInfoView;
    private SeekBar touchScaleBar;
    private TextView touchScaleValue;
    private boolean importing;
    private boolean lastPaused;
    private boolean lastPausedSafe;
    private long expectPausedUntil;
    private final Runnable pauseRefreshRunnable = new Runnable() {
        @Override
        public void run() {
            refreshGameControls();
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(buildUi());
    }

    @Override
    protected void onResume() {
        super.onResume();
        Intent intent = getIntent();
        if (intent != null && intent.getBooleanExtra(EXTRA_GAME_PAUSED, false)) {
            // The game thread can take a moment to park after Back: poll until the pause is visible.
            expectPausedUntil = SystemClock.uptimeMillis() + 3000;
        }
        if (!importing) {
            refreshStatus();
        }
        refreshGameControls();
    }

    @Override
    protected void onPause() {
        if (pauseInfoView != null) {
            pauseInfoView.removeCallbacks(pauseRefreshRunnable);
        }
        super.onPause();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (intent != null && intent.getBooleanExtra(EXTRA_GAME_PAUSED, false)) {
            expectPausedUntil = SystemClock.uptimeMillis() + 3000;
        }
        refreshGameControls();
    }

    @Override
    public void onBackPressed() {
        // Back from the pause screen returns to the paused game (same as "Continue");
        // GameActivity.onResume() resumes the native threads after SDL's own resume.
        if (lastPaused) {
            finish();
            return;
        }
        super.onBackPressed();
    }

    /** Программная разметка: скролл + вертикальная колонка на тёмном фоне. */
    private View buildUi() {
        // Full-screen backdrop from the title screenshot, dimmed so the controls stay readable.
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xFF000000);
        ImageView backdrop = new ImageView(this);
        backdrop.setImageResource(R.drawable.launcher_background);
        backdrop.setScaleType(ImageView.ScaleType.FIT_CENTER);
        root.addView(backdrop, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        View scrim = new View(this);
        scrim.setBackgroundColor(0x99000000);
        root.addView(scrim, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(0x00000000);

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

        // Пауза/продолжение: GameActivity остаётся под лаунчером, кнопки управляют нативным ядром.
        pauseInfoView = new TextView(this);
        pauseInfoView.setText(R.string.pause_info_none);
        pauseInfoView.setTextSize(14f);
        pauseInfoView.setTextColor(0xFF9AA0A6);
        LinearLayout.LayoutParams pauseInfoParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        pauseInfoParams.topMargin = dp(20);
        pauseInfoView.setLayoutParams(pauseInfoParams);
        column.addView(pauseInfoView);

        continueButton = new Button(this);
        continueButton.setText(R.string.continue_button);
        continueButton.setMinHeight(dp(56));
        continueButton.setTextSize(16f);
        continueButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                onContinueClicked();
            }
        });
        LinearLayout.LayoutParams continueParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        continueParams.topMargin = dp(8);
        column.addView(continueButton, continueParams);

        LinearLayout pauseButtons = new LinearLayout(this);
        pauseButtons.setOrientation(LinearLayout.HORIZONTAL);

        saveButton = new Button(this);
        saveButton.setText(R.string.save_button);
        saveButton.setMinHeight(dp(56));
        saveButton.setTextSize(16f);
        saveButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                onSaveClicked();
            }
        });
        pauseButtons.addView(saveButton, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        exitButton = new Button(this);
        exitButton.setText(R.string.exit_button);
        exitButton.setMinHeight(dp(56));
        exitButton.setTextSize(16f);
        exitButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                onExitClicked();
            }
        });
        LinearLayout.LayoutParams exitParams =
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        exitParams.leftMargin = dp(12);
        pauseButtons.addView(exitButton, exitParams);
        LinearLayout.LayoutParams pauseButtonsParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        pauseButtonsParams.topMargin = dp(8);
        column.addView(pauseButtons, pauseButtonsParams);

        // Масштаб экранного управления: лаунчер пишет значение в filesDir/game/touch_scale.cfg,
        // его читает presenter.cpp (файл перечитывается на лету).
        TextView scaleTitle = new TextView(this);
        scaleTitle.setText(R.string.touch_scale_title);
        scaleTitle.setTextSize(16f);
        scaleTitle.setTextColor(0xFFF2F2F2);
        LinearLayout.LayoutParams scaleTitleParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        scaleTitleParams.topMargin = dp(28);
        scaleTitle.setLayoutParams(scaleTitleParams);
        column.addView(scaleTitle);

        touchScaleValue = new TextView(this);
        touchScaleValue.setTextSize(15f);
        touchScaleValue.setTextColor(0xFFCFD8DC);
        LinearLayout.LayoutParams scaleValueParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        scaleValueParams.topMargin = dp(4);
        touchScaleValue.setLayoutParams(scaleValueParams);
        column.addView(touchScaleValue);

        touchScaleBar = new SeekBar(this);
        touchScaleBar.setMax(Math.round((TOUCH_SCALE_MAX - TOUCH_SCALE_MIN) / TOUCH_SCALE_STEP));
        int progress = Math.round((readTouchScale() - TOUCH_SCALE_MIN) / TOUCH_SCALE_STEP);
        if (progress < 0) progress = 0;
        if (progress > touchScaleBar.getMax()) progress = touchScaleBar.getMax();
        touchScaleBar.setProgress(progress);
        updateTouchScaleLabel(scaleFromProgress(progress));
        LinearLayout.LayoutParams scaleBarParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        scaleBarParams.topMargin = dp(8);
        touchScaleBar.setLayoutParams(scaleBarParams);
        touchScaleBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                float value = scaleFromProgress(progress);
                updateTouchScaleLabel(value);
                if (fromUser) {
                    writeTouchScale(value);
                }
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
            }
        });
        column.addView(touchScaleBar);

        TextView scaleHint = new TextView(this);
        scaleHint.setText(R.string.touch_scale_hint);
        scaleHint.setTextSize(13f);
        scaleHint.setTextColor(0xFF9AA0A6);
        LinearLayout.LayoutParams scaleHintParams =
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
        scaleHintParams.topMargin = dp(2);
        scaleHint.setLayoutParams(scaleHintParams);
        column.addView(scaleHint);

        scroll.addView(column);
        root.addView(scroll, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        return root;
    }

    /** Обновляет статус DATA.DAT; доступность кнопок учитывает паузу игры. */
    private void refreshStatus() {
        File data = new File(getFilesDir(), "game/" + DATA_NAME);
        if (data.isFile()) {
            statusView.setText(getString(R.string.status_found,
                    Formatter.formatShortFileSize(this, data.length())));
        } else if (assetDataExists()) {
            statusView.setText(R.string.status_asset);
        } else {
            statusView.setText(R.string.status_missing);
        }
        refreshGameControls();
    }

    private boolean nativeGameActive() {
        try {
            return GameNative.isGameActive();
        } catch (Throwable t) {
            Log.i(TAG, "GameNative active query failed: " + t);
            return false;
        }
    }

    private boolean nativeGamePaused() {
        try {
            return GameNative.isGamePaused();
        } catch (Throwable t) {
            Log.i(TAG, "GameNative query failed: " + t);
            return false;
        }
    }

    private boolean nativeGamePausedSafe() {
        try {
            return GameNative.isGamePausedSafe();
        } catch (Throwable t) {
            Log.i(TAG, "GameNative safe query failed: " + t);
            return false;
        }
    }

    private File saveFile() {
        return new File(new File(getFilesDir(), "game"), GameActivity.SAVE_FILE);
    }

    private boolean saveFileExists() {
        File f = saveFile();
        return f.isFile() && f.length() > 0;
    }

    /**
     * Обновляет кнопки «Играть», «Продолжить», «Сохранить», «Выход» по состоянию нативного ядра:
     * живая пауза (и её безопасность для снимка) или сохранение, оставшееся с прошлого запуска.
     */
    private void refreshGameControls() {
        boolean active = nativeGameActive();
        boolean paused = nativeGamePaused();
        boolean safe = paused && nativeGamePausedSafe();
        lastPaused = paused;
        lastPausedSafe = safe;
        if (paused) expectPausedUntil = 0;
        final boolean gamePresent = active || paused;
        final boolean waitingForPause = !gamePresent && SystemClock.uptimeMillis() < expectPausedUntil;
        boolean saved = saveFileExists();
        boolean hasData = dataAvailable();
        if (playButton != null) {
            playButton.setEnabled(hasData && !gamePresent && !importing);
        }
        if (continueButton != null) {
            continueButton.setEnabled(gamePresent || saved);
        }
        if (saveButton != null) {
            saveButton.setEnabled(paused && safe);
        }
        if (exitButton != null) {
            exitButton.setEnabled(gamePresent);
        }
        if (pauseInfoView != null) {
            if (paused && safe) {
                pauseInfoView.setText(R.string.pause_info_live);
            } else if (gamePresent) {
                pauseInfoView.setText(R.string.pause_info_live_busy);
            } else if (saved) {
                pauseInfoView.setText(R.string.pause_info_saved);
            } else {
                pauseInfoView.setText(R.string.pause_info_none);
            }
            // The game thread may take a moment to park after Back. While a session exists and is
            // not at a save-safe pause, poll until it reaches one (or leaves the launcher).
            pauseInfoView.removeCallbacks(pauseRefreshRunnable);
            if ((gamePresent && !safe) || waitingForPause) {
                pauseInfoView.postDelayed(pauseRefreshRunnable, paused ? 250 : 100);
            }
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
        if (nativeGameActive() || nativeGamePaused()) {
            Toast.makeText(this, R.string.pause_game_running, Toast.LENGTH_SHORT).show();
            return;
        }
        if (dataAvailable()) {
            // A fresh game: no EXTRA_LOAD_SAVE, the native side unsets V2_LOAD_STATE.
            startActivity(new Intent(this, GameActivity.class));
        } else {
            // Кнопка при отсутствии данных disabled; это страховка.
            Toast.makeText(this, R.string.toast_missing, Toast.LENGTH_SHORT).show();
        }
    }

    /** «Продолжить»: вернуться в живую паузу или загрузить сохранённый снимок. */
    private void onContinueClicked() {
        if (nativeGameActive() || nativeGamePaused()) {
            // Reveals the paused GameActivity below in the same task; its onResume() resumes the native threads.
            finish();
            return;
        }
        if (saveFileExists()) {
            if (!dataAvailable()) {
                Toast.makeText(this, R.string.toast_missing, Toast.LENGTH_SHORT).show();
                return;
            }
            Intent intent = new Intent(this, GameActivity.class);
            intent.putExtra(GameActivity.EXTRA_LOAD_SAVE, true);
            startActivity(intent);
        } else {
            Toast.makeText(this, R.string.no_saved_game, Toast.LENGTH_SHORT).show();
        }
    }

    /** «Сохранить»: снимок пишется на игровом потоке в v2_android_save.state. */
    private void onSaveClicked() {
        int result;
        try {
            result = GameNative.saveGame();
        } catch (Throwable t) {
            Log.e(TAG, "saveGame failed", t);
            result = -99;
        }
        if (result == 0) {
            Toast.makeText(this, R.string.save_ok, Toast.LENGTH_SHORT).show();
        } else if (result == -2) {
            Toast.makeText(this, R.string.save_not_ready, Toast.LENGTH_SHORT).show();
        } else {
            Toast.makeText(this, R.string.save_failed, Toast.LENGTH_SHORT).show();
        }
        refreshGameControls();
    }

    /** «Выход»: будит потоки игры для завершения и закрывает приложение. */
    private void onExitClicked() {
        try {
            GameNative.exitGame();
        } catch (Throwable t) {
            Log.w(TAG, "exitGame failed", t);
        }
        finishAffinity();
        // SDL's native main is single-shot per process; a cached process must not be reused.
        android.os.Process.killProcess(android.os.Process.myPid());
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

    private float scaleFromProgress(int progress) {
        if (progress < 0) progress = 0;
        return TOUCH_SCALE_MIN + progress * TOUCH_SCALE_STEP;
    }

    private void updateTouchScaleLabel(float value) {
        touchScaleValue.setText(getString(R.string.touch_scale_value,
                Math.round(value * 100.0f)));
    }

    private float clampTouchScale(float value) {
        if (value < TOUCH_SCALE_MIN) return TOUCH_SCALE_MIN;
        if (value > TOUCH_SCALE_MAX) return TOUCH_SCALE_MAX;
        return value;
    }

    private File touchScaleFile() {
        return new File(new File(getFilesDir(), "game"), TOUCH_SCALE_NAME);
    }

    /** Читает сохранённый масштаб (по умолчанию 100 %). */
    private float readTouchScale() {
        File file = touchScaleFile();
        if (!file.isFile()) {
            return TOUCH_SCALE_DEFAULT;
        }
        java.io.BufferedReader reader = null;
        try {
            reader = new java.io.BufferedReader(new java.io.InputStreamReader(
                    new java.io.FileInputStream(file), "US-ASCII"));
            String line = reader.readLine();
            if (line != null) {
                float value = Float.parseFloat(line.trim());
                if (!Float.isNaN(value)) {
                    return clampTouchScale(value);
                }
            }
        } catch (Exception e) {
            Log.i(TAG, "touch_scale.cfg read failed: " + e.getMessage());
        } finally {
            if (reader != null) {
                try {
                    reader.close();
                } catch (IOException ignored) {
                }
            }
        }
        return TOUCH_SCALE_DEFAULT;
    }

    /** Сохраняет масштаб атомарно, чтобы presenter не прочитал половину файла. */
    private void writeTouchScale(float value) {
        value = clampTouchScale(value);
        File gameDir = new File(getFilesDir(), "game");
        if (!gameDir.isDirectory() && !gameDir.mkdirs()) {
            Log.w(TAG, "Cannot create game dir for touch_scale.cfg");
            return;
        }
        File target = new File(gameDir, TOUCH_SCALE_NAME);
        File tmp = new File(gameDir, TOUCH_SCALE_NAME + ".tmp");
        FileOutputStream out = null;
        try {
            out = new FileOutputStream(tmp);
            out.write(String.format(Locale.US, "%.2f\n", value).getBytes("US-ASCII"));
            out.flush();
            out.close();
            out = null;
            if (!tmp.renameTo(target)) {
                if (!target.delete() || !tmp.renameTo(target)) {
                    throw new IOException("Cannot replace touch_scale.cfg");
                }
            }
        } catch (Exception e) {
            Log.e(TAG, "touch_scale.cfg write failed", e);
            if (out != null) {
                try {
                    out.close();
                } catch (IOException ignored) {
                }
            }
            if (tmp.exists() && !tmp.delete()) {
                Log.w(TAG, "Cannot remove " + tmp.getAbsolutePath());
            }
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}