#include "CatBuildAndroid/AndroidTools.h"

#include "CatBuildAndroid/Files.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>

namespace CatBuildAndroid {

namespace {

#if defined(_WIN32)
constexpr const char *kExe = ".exe", *kBat = ".bat";
#else
constexpr const char *kExe = "", *kBat = "";
#endif

std::string Env(const char *name) {
  const char *value = std::getenv(name);
  return value ? value : "";
}

// "35.0.0" < "36.1.0", by number.
std::vector<int> VersionOf(const std::string &name) {
  std::vector<int> parts;
  std::string current;
  for (char c : name + ".") {
    if (std::isdigit((unsigned char)c))
      current += c;
    else if (!current.empty()) {
      parts.push_back(std::stoi(current));
      current.clear();
    }
  }
  return parts;
}

// The newest subfolder of `dir` (by version number) that `accept`s.
template <typename Accept> fs::path Newest(const fs::path &dir, Accept accept) {
  fs::path best;
  std::vector<int> bestVersion;
  std::error_code ec;
  for (const auto &entry : fs::directory_iterator(dir, ec)) {
    if (!entry.is_directory() || !accept(entry.path()))
      continue;
    const std::vector<int> version = VersionOf(entry.path().filename().string());
    if (best.empty() || version > bestVersion) {
      best = entry.path();
      bestVersion = version;
    }
  }
  return best;
}

fs::path FindSdk() {
  std::vector<fs::path> candidates;
  for (const char *name : {"ANDROID_HOME", "ANDROID_SDK_ROOT"})
    if (std::string v = Env(name); !v.empty())
      candidates.emplace_back(v);
#if defined(_WIN32)
  if (std::string local = Env("LOCALAPPDATA"); !local.empty())
    candidates.push_back(fs::path(local) / "Android/Sdk");
#else
  if (std::string home = Env("HOME"); !home.empty())
    candidates.push_back(fs::path(home) / "Android/Sdk");
  candidates.emplace_back("/opt/android-sdk");
#endif
  std::error_code ec;
  for (const fs::path &dir : candidates)
    if (fs::is_directory(dir / "platforms", ec) || fs::is_directory(dir / "build-tools", ec))
      return dir;
  return {};
}

fs::path FindJdkTool(const std::string &name) {
  if (std::string home = Env("JAVA_HOME"); !home.empty()) {
    const fs::path tool = fs::path(home) / "bin" / (name + kExe);
    std::error_code ec;
    if (fs::exists(tool, ec))
      return tool;
  }
  return FindProgram(name);
}

} // namespace

std::string AbiTriple(const std::string &abi) {
  if (abi == "arm64-v8a")
    return "aarch64-linux-android";
  if (abi == "x86_64")
    return "x86_64-linux-android";
  if (abi == "armeabi-v7a")
    return "arm-linux-androideabi";
  return abi;
}

AndroidTools FindAndroidTools() {
  AndroidTools t;
  std::vector<std::string> missing;
  std::error_code ec;

  t.Sdk = FindSdk();
  if (t.Sdk.empty())
    missing.push_back("the Android SDK (Android Studio, or the command-line tools; or set ANDROID_HOME)");
  else {
    t.BuildTools = Newest(t.Sdk / "build-tools", [](const fs::path &dir) {
      std::error_code e;
      return fs::exists(dir / (std::string("aapt2") + kExe), e);
    });
    if (t.BuildTools.empty())
      missing.push_back("SDK build-tools (sdkmanager \"build-tools;36.0.0\")");
    else {
      t.Aapt2 = t.BuildTools / (std::string("aapt2") + kExe);
      t.Zipalign = t.BuildTools / (std::string("zipalign") + kExe);
      t.Apksigner = t.BuildTools / (std::string("apksigner") + kBat);
    }
    const fs::path platform = Newest(t.Sdk / "platforms", [](const fs::path &dir) {
      std::error_code e;
      return fs::exists(dir / "android.jar", e);
    });
    if (platform.empty())
      missing.push_back("an SDK platform (sdkmanager \"platforms;android-36\")");
    else {
      t.AndroidJar = platform / "android.jar";
      const std::vector<int> v = VersionOf(platform.filename().string());
      t.Platform = v.empty() ? 0 : v.front();
    }
  }

  for (const char *name : {"ANDROID_NDK_HOME", "ANDROID_NDK_ROOT"})
    if (std::string v = Env(name); !v.empty() && fs::is_directory(fs::path(v) / "toolchains", ec)) {
      t.Ndk = v;
      break;
    }
  if (t.Ndk.empty() && !t.Sdk.empty())
    t.Ndk = Newest(t.Sdk / "ndk", [](const fs::path &dir) {
      std::error_code e;
      return fs::is_directory(dir / "toolchains/llvm", e);
    });
  if (t.Ndk.empty())
    missing.push_back("the Android NDK (sdkmanager \"ndk;27.0.12077973\", or set ANDROID_NDK_HOME)");
  else {
    const fs::path prebuilt = Newest(t.Ndk / "toolchains/llvm/prebuilt", [](const fs::path &) { return true; });
    t.Strip = prebuilt / "bin" / (std::string("llvm-strip") + kExe);
    t.Clang = prebuilt / "bin" / (std::string("clang++") + kExe);
    t.Nm = prebuilt / "bin" / (std::string("llvm-nm") + kExe);
    t.Readelf = prebuilt / "bin" / (std::string("llvm-readelf") + kExe);
    t.NdkSysrootLib = prebuilt / "sysroot/usr/lib";
  }

  t.Jar = FindJdkTool("jar");
  t.Keytool = FindJdkTool("keytool");
  if (t.Jar.empty() || t.Keytool.empty() || FindJdkTool("java").empty())
    missing.push_back("a JDK (17 or newer; set JAVA_HOME): apksigner runs on it");

  for (size_t i = 0; i < missing.size(); ++i)
    t.Missing += (i ? "; " : "") + missing[i];
  return t;
}

} // namespace CatBuildAndroid
