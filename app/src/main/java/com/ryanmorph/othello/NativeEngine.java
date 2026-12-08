package com.ryanmorph.othello;

public final class NativeEngine {
    static {
        System.loadLibrary("ryanmorph_engine");
        nativeInit();
    }

    public static native void nativeInit();
    public static native String nativeAnalyze(String blackHex, String whiteHex, int turn, int varId, int mode, String histJson);
    public static native void nativeCancel();
    public static native void nativeClearTT();
}
