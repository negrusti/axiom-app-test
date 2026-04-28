package com.axiom.headingdisplay;

final class HeadingNative {
    static {
        System.loadLibrary("heading-reader");
    }

    private HeadingNative() {
    }

    static native boolean startReader(String interfaceName);

    static native void stopReader();

    static native float getLatestHeading();

    static native boolean hasHeading();

    static native String getStatusMessage();
}
