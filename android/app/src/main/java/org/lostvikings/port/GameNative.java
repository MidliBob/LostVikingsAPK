package org.lostvikings.port;

/**
 * JNI-мост к нативному ядру игры (libmain.so). Загружаем SDL2 и main сразу: лаунчер
 * запрашивает состояние паузы ещё до создания GameActivity.
 */
public final class GameNative {
    static {
        System.loadLibrary("SDL2");
        System.loadLibrary("main");
    }

    private GameNative() {
    }

    /** Просит игру встать на паузу и ждёт подтверждения (до ~1.2 с). */
    public static native boolean pauseGame();

    /** Снимает паузу: игра и презентер продолжают работу с того же места. */
    public static native void resumeGame();

    public static native boolean isGameActive();

    public static native boolean isGamePaused();

    /** Пауза на границе кадра: только в этом состоянии безопасно сохранять снимок. */
    public static native boolean isGamePausedSafe();

    /**
     * Сохраняет снимок состояния на игровом потоке.
     * 0 — успех, -2 — игра не на паузе/не в безопасной точке, -3 — таймаут.
     */
    public static native int saveGame();

    /** Будит игровой и презентационный потоки и просит завершить игру. */
    public static native void exitGame();
}
