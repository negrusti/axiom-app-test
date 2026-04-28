package com.axiom.headingdisplay;

final class HeadingNative {
    static final int DECODE_MODE_FLOAT32 = 0;
    static final int DECODE_MODE_U16 = 1;

    static {
        System.loadLibrary("heading-reader");
    }

    private HeadingNative() {
    }

    static native boolean startReader(
            String interfaceName,
            int canId,
            int payloadOffset,
            int decodeMode,
            boolean littleEndian,
            float scale,
            float additiveOffset);

    static native void stopReader();

    static native float getLatestHeading();

    static native boolean hasHeading();

    static native String getStatusMessage();
}
