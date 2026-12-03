# CatBuild-Android

[CatEngine](https://github.com/Anythingsoup01/CatEngine-CPP)'s Android build platform: what
**File > Build Game > Android** makes a game with. It makes a signed APK for Android phones and
tablets, or for Meta Quest. It's a shared library the editor loads, like
[CatBuild-Linux](https://github.com/Anythingsoup01/CatBuild-Linux), and it builds and runs on
Linux and Windows hosts. It needs no Gradle and no Java code.

## Targets

The editor asks it what it can build for when the Build menu opens:

| Target | ABI | Device |
|---|---|---|
| Phones and tablets | `arm64-v8a` | `Phone` |
| Emulator | `x86_64` | `Phone` |
| Meta Quest | `arm64-v8a` | `Quest` |

A target is greyed out, with the reason, until this computer has:
- the Android tools (below)
- the engine built for that ABI (below)

## What it makes

```
<Output>/<Name>/<Name>.apk    install it: adb install -r <Name>.apk
<Output>/<Name>/.build/       what went into it (replaced each build)
```

Inside the APK:

```
AndroidManifest.xml           a NativeActivity: no Java, the engine is the app
lib/<abi>/libCatRuntime.so    the engine and the player, with every shader the game uses
                              compiled into it (SPIR-V)
lib/<abi>/libc++_shared.so    the C++ runtime it shares with the physics engines
lib/<abi>/libCatPhysics*.so   the physics engines
assets/CatGame.yaml           what the player reads to find the rest
assets/CatFiles.txt           every asset: the app unpacks them into its own storage on its
                              first start after an install (the engine reads files)
assets/Game/                  the project: its .catproj and assets
assets/Resources/             the engine's fonts, icons... (not its shader sources)
assets/Physics/               the physics engines' manifests
```

The **phone** manifest:
- requires Vulkan 1.3 (the renderer's)
- runs in landscape, either way up
- runs on Android 10 (API 29) or newer

The **Quest** manifest adds:
- the VR launcher category
- head tracking, required
- optional hand tracking
- the supported headsets (Quest 2, Pro, 3, 3S)
- the OpenXR runtime-broker permissions and queries the OpenXR loader needs

The package name is `com.catengine.<name>`. The APK is signed with Android's debug key,
`~/.android/debug.keystore`; one is made with the JDK's `keytool` when there's none.

Shaders are handled as in CatBuild-Linux: every shader the game compiles is compiled to SPIR-V.
The pack is appended to `libCatRuntime.so` after it's stripped. The app installs with its native
libraries extracted, so the engine reads the pack back from its own file.

## The tools it needs

Found on Linux or Windows:

| Tool | Where it's looked for |
|---|---|
| SDK (build-tools, a platform) | `$ANDROID_HOME`, `$ANDROID_SDK_ROOT`, `~/Android/Sdk`, `%LOCALAPPDATA%\Android\Sdk` |
| NDK | `$ANDROID_NDK_HOME`, `$ANDROID_NDK_ROOT`, else the newest in `<SDK>/ndk` |
| JDK 17+ | `$JAVA_HOME`, else the PATH |

From the SDK it uses the newest build-tools and platform. It runs:
- `aapt2` to make the APK
- the JDK's `jar` to add the libraries, uncompressed
- `zipalign` to align it
- `apksigner` to sign it
- the NDK's `llvm-strip` to strip the libraries

## The engine's Android binaries

For each ABI, it takes the engine from the first of these that exists:
1. `$CATBUILD_ANDROID_RUNTIME/android-<abi>/`
2. `Runtime/android-<abi>/` beside this library
3. the engine's Android build, `<CatEngine>/build-android/<abi>/`

Each holds `CatRuntime/libCatRuntime.so` and `Physics/` (the engines' manifests and libraries).

The engine's `build-android.sh` makes them, with the NDK (it downloads and builds libffi, which
the NDK hasn't): `./build-android.sh` for both ABIs, or `./build-android.sh arm64-v8a`. CatHub runs
it when an engine is installed with this platform, after building the platform.

On the device the engine is NativeActivity (`android_native_app_glue`): its window, touch (the
first finger is the mouse), keys (Back is Escape) and its leaving for the background and coming
back. The engine's log is in logcat: `adb logcat -s CatEngine`.

The game needs a **Vulkan 1.3** GPU: most phones from 2022 on (Android 13+), and Meta Quest 3.
An emulator needs the host's GPU (`-gpu host`).

## Scripts

The editor builds a project's scripts for Android itself, with the NDK's clang, against the
engine's Android script core (`build-android/<abi>/CatScriptCore/libCatScriptCore.so`, which
`build-android.sh` builds). Their errors show in the editor's Console like any script error.
The objects are kept in `<project>/.capy-targets/Android-<abi>`, so only changed scripts compile
again.

The device can't read a library's classes (it has no libdwarf), so the editor reads them when it
builds the scripts, into a layouts file. In the APK the scripts are `lib/<abi>/libCatScripts.so`
beside `libCatScriptCore.so`, and the layouts are in `assets/Scripts/`.

## Not yet

- **Multi-touch** for games (touch is the mouse for now), the on-screen keyboard, and gamepads.
- **Release signing** with a key of your own, and a version code per build.
- **Build And Run** (installing with `adb` and starting it).

## Building it

CatHub installs it with an engine: tick it when installing a version, or add it on the
version's page. It's built against that engine into `<engine>/build/BuildPlatforms/Android/bin`,
with its manifest `Android.catbuild`, and shows in the editor's Build panel while it's flagged
Visible there.

By hand (working on it):

```sh
cmake -B build -DCATENGINE_SOURCE_DIR=<CatEngine>/CatEngine/src
cmake --build build
```

Then point the editor at it: `CE_BUILD_PLATFORMS_PATH=<here>/build/BuildPlatforms`.

It links shaderc:
- **Linux:** the `shaderc` package.
- **Windows:** the Vulkan SDK.
