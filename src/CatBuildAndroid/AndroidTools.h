#pragma once

// The Android SDK, NDK and JDK tools a build uses, found on a Linux or Windows host:
//   SDK   $ANDROID_HOME, $ANDROID_SDK_ROOT, ~/Android/Sdk, %LOCALAPPDATA%\Android\Sdk
//   NDK   $ANDROID_NDK_HOME, $ANDROID_NDK_ROOT, else the newest in <SDK>/ndk
//   build-tools and platform: the newest in the SDK
//   JDK   $JAVA_HOME, else the PATH (apksigner runs on Java; jar and keytool come with it)

#include <filesystem>
#include <string>

namespace CatBuildAndroid {

namespace fs = std::filesystem;

struct AndroidTools {
  fs::path Sdk, Ndk, BuildTools;
  int Platform = 0;      // the newest SDK platform (API level) installed
  fs::path AndroidJar;   // <SDK>/platforms/android-<Platform>/android.jar
  fs::path Aapt2, Zipalign, Apksigner;
  fs::path Jar, Keytool; // the JDK's
  fs::path Strip;        // the NDK's llvm-strip
  fs::path Clang, Nm;    // the NDK's clang++ and llvm-nm (a game's scripts are built with them)
  fs::path Readelf;      // the NDK's llvm-readelf (which libraries the scripts need)
  fs::path NdkSysrootLib; // <NDK>/toolchains/llvm/prebuilt/<host>/sysroot/usr/lib (libc++_shared.so per triple)

  std::string Missing;   // what isn't there, and how to get it ("" when everything is)
  bool Complete() const { return Missing.empty(); }
};

AndroidTools FindAndroidTools();

// The NDK's name for an ABI's target ("arm64-v8a" -> "aarch64-linux-android").
std::string AbiTriple(const std::string &abi);

} // namespace CatBuildAndroid
