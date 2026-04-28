# Axiom Heading Display

Minimal Android app for an embedded `800x480` landscape display that shows a large heading value read from SocketCAN.

## Target

- Android 6.0 compatible via `minSdk 23`
- `armeabi-v7a` only
- Full-screen landscape UI sized for `800x480`

## SocketCAN assumptions

Android does not provide a Java SocketCAN API, so the app reads CAN frames through JNI in [`app/src/main/cpp/heading_reader.cpp`](/C:/Gregor/Projects/Axiom%20Test%20App/app/src/main/cpp/heading_reader.cpp).

The default app configuration is in [`MainActivity.java`](/C:/Gregor/Projects/Axiom%20Test%20App/app/src/main/java/com/axiom/headingdisplay/MainActivity.java):

- interface: `can0`
- CAN ID filter: `0x100`
- payload offset: `0`
- decode mode: `float32`
- byte order: little-endian
- scale: `1.0`
- offset: `0.0`

If your heading sensor uses another CAN ID or format, adjust those constants before building.

Supported decode modes:

- `HeadingNative.DECODE_MODE_FLOAT32`
- `HeadingNative.DECODE_MODE_U16`

For `DECODE_MODE_U16`, the app applies `heading = raw * scale + offset`.

## CI

GitHub Actions workflow: [`.github/workflows/android-ci.yml`](/C:/Gregor/Projects/Axiom%20Test%20App/.github/workflows/android-ci.yml)

It installs:

- Android platform `34`
- Build tools `34.0.0`
- CMake `3.22.1`
- NDK `26.3.11579264`

Then it builds `:app:assembleDebug` and uploads the debug APK as a workflow artifact.

## Notes

- The app does not attempt a local build in this workspace.
- Raw CAN socket access on Android depends on the kernel and device image exposing SocketCAN and allowing the process to open `PF_CAN` sockets.
