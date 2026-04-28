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
- PGN: `127250` (`Vessel Heading`)
- frame type: 29-bit NMEA 2000 extended CAN frame

The native reader now expects NMEA 2000 `PGN 127250` and decodes heading from bytes `1-2` of the payload as an unsigned little-endian value in units of `0.0001` radians, then converts it to degrees for display.

The relevant payload format is:

- byte `0`: SID
- bytes `1-2`: heading
- bytes `3-4`: deviation
- bytes `5-6`: variation
- byte `7`: reference bits

If your source does not publish `PGN 127250`, the reader logic will need to be adjusted.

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
