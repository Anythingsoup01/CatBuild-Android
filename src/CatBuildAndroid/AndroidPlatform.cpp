// ---------------------------------------------------------------------------------------------
// The Android build platform: a game as a signed APK, for phones and tablets or for Meta Quest.
//
//   <Output>/<Name>/<Name>.apk      install it: adb install -r <Name>.apk
//   <Output>/<Name>/.build/         what went into it (kept for a look; replaced each build)
//
// Inside the APK:
//   AndroidManifest.xml             a NativeActivity (no Java): libCatRuntime.so is the app
//   lib/<abi>/libCatRuntime.so      the engine and the player, with every shader the game uses
//                                   compiled into it (SPIR-V)
//   lib/<abi>/libc++_shared.so      the C++ runtime they share with the physics engines
//   lib/<abi>/libCatPhysics*.so     the physics engines
//   lib/<abi>/libCatScriptCore.so   the script core, and the game's scripts (libCatScripts.so):
//   lib/<abi>/libCatScripts.so      built by the editor with the NDK's clang (the targets'
//                                   ScriptToolchain), loaded by name
//   lib/<abi>/libopenxr_loader.so   what the engine (its XR) and the scripts link besides, from
//                                   the engine's Android deps
//   assets/Scripts/                 the scripts' classes (read on the computer that built them:
//                                   the device can't) and the script core's headers
//   assets/CatGame.yaml             what the player reads to find everything below
//   assets/CatFiles.txt             every asset, which the app unpacks into its storage on its
//                                   first start (the engine reads files; assets aren't)
//   assets/Game/                    the project: its .catproj and assets
//   assets/Resources/               the engine's fonts, icons... (not its shader sources)
//   assets/Physics/                 the physics engines' manifests
//
// The engine's Android binaries for an ABI come from its Android build
// (<engine>/build-android/<abi>: CatRuntime/libCatRuntime.so, Physics/), or a runtime folder:
// Runtime/android-<abi>/ beside this library, or $CATBUILD_ANDROID_RUNTIME/android-<abi>.
// ---------------------------------------------------------------------------------------------

#include "CatBuildAndroid/AndroidTools.h"
#include "CatBuildAndroid/Files.h"
#include "CatBuildAndroid/ShaderCompiler.h"

#include <CatEngine/Build/BuildPlatformAPI.h>
#include <CatEngine/Build/ShaderPack.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace CatBuildAndroid {

namespace {

constexpr int kMinSdk = 29; // Android 10: Quest 2's oldest OS (the renderer needs a Vulkan 1.3 GPU besides)

struct TargetSpec {
  const char *Abi;
  const char *Device;
  const char *DisplayName;
};
const std::vector<TargetSpec> kTargets = {
    {"arm64-v8a", "Phone", "Phones and tablets (arm64-v8a)"},
    {"x86_64", "Phone", "Emulator (x86_64)"},
    {"arm64-v8a", "Quest", "Meta Quest (arm64-v8a)"},
};

// The engine's Android binaries for an ABI.
struct Runtime {
  fs::path Library;    // libCatRuntime.so: the engine and the player
  fs::path Physics;    // the physics engines' folder (manifests and libraries)
  fs::path ScriptCore; // libCatScriptCore.so (empty: an engine built before scripts ran on Android)
  fs::path Deps;       // what build-android.sh downloaded and built (deps/openxr: the OpenXR loader)
};

// Where libraries packages' scripts link are, in an engine's Android build: their headers and
// libraries (deps/<name>/include, deps/<name>/lib).
std::vector<fs::path> DepFolders(const fs::path &deps, const char *sub) {
  std::vector<fs::path> out;
  std::error_code ec;
  if (deps.empty() || !fs::is_directory(deps, ec))
    return out;
  for (const auto &entry : fs::directory_iterator(deps, ec))
    if (entry.is_directory() && fs::is_directory(entry.path() / sub, ec))
      out.push_back(entry.path() / sub);
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<fs::path> RuntimeFolders(const fs::path &engineRoot, const std::string &abi) {
  std::vector<fs::path> places;
  if (const char *env = std::getenv("CATBUILD_ANDROID_RUNTIME"); env && *env)
    places.push_back(fs::path(env) / ("android-" + abi));
  if (const fs::path self = OwnLibrary(); !self.empty())
    places.push_back(self.parent_path() / "Runtime" / ("android-" + abi));
  places.push_back(engineRoot / "build-android" / abi);
  return places;
}

Runtime FindRuntime(const fs::path &engineRoot, const std::string &abi) {
  std::error_code ec;
  for (const fs::path &dir : RuntimeFolders(engineRoot, abi))
    if (fs::exists(dir / "CatRuntime/libCatRuntime.so", ec)) {
      const fs::path core = dir / "CatScriptCore/libCatScriptCore.so";
      return {dir / "CatRuntime/libCatRuntime.so", dir / "Physics", fs::exists(core, ec) ? core : fs::path(), dir / "deps"};
    }
  return {};
}

std::string XmlEscape(const std::string &s) {
  std::string out;
  for (char c : s) {
    switch (c) {
    case '&': out += "&amp;"; break;
    case '<': out += "&lt;"; break;
    case '>': out += "&gt;"; break;
    case '"': out += "&quot;"; break;
    case '\'': out += "&apos;"; break;
    default: out += c;
    }
  }
  return out;
}

// com.catengine.<name>: lower-case letters, digits and '_', starting with a letter.
std::string PackageName(const std::string &name) {
  std::string id;
  for (char c : name)
    if (std::isalnum((unsigned char)c) || c == '_')
      id += (char)std::tolower((unsigned char)c);
  if (id.empty() || !std::isalpha((unsigned char)id.front()))
    id = "game" + id;
  return "com.catengine." + id;
}

std::string Manifest(const CatBuild::Request &request, const std::string &package, bool quest) {
  std::string m;
  m += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
  m += "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\"\n";
  m += "    package=\"" + package + "\" android:installLocation=\"auto\">\n";
  // Vulkan 1.3 (the renderer's: dynamic rendering, synchronization2); a Quest app says it's a VR
  // app, and which headsets.
  m += "  <uses-feature android:name=\"android.hardware.vulkan.version\" android:version=\"0x403000\" android:required=\"true\"/>\n";
  if (quest) {
    m += "  <uses-feature android:name=\"android.hardware.vr.headtracking\" android:version=\"1\" android:required=\"true\"/>\n";
    m += "  <uses-feature android:name=\"oculus.software.handtracking\" android:required=\"false\"/>\n";
    m += "  <uses-permission android:name=\"com.oculus.permission.HAND_TRACKING\"/>\n";
    // The OpenXR loader finds the headset's runtime through its broker.
    m += "  <uses-permission android:name=\"org.khronos.openxr.permission.OPENXR\"/>\n";
    m += "  <uses-permission android:name=\"org.khronos.openxr.permission.OPENXR_SYSTEM\"/>\n";
    m += "  <queries>\n";
    m += "    <provider android:authorities=\"org.khronos.openxr.runtime_broker;org.khronos.openxr.system_runtime_broker\"/>\n";
    m += "    <intent><action android:name=\"org.khronos.openxr.OpenXRRuntimeService\"/></intent>\n";
    m += "  </queries>\n";
  }
  m += "  <uses-permission android:name=\"android.permission.INTERNET\"/>\n";
  m += "  <application android:label=\"" + XmlEscape(request.Title) + "\" android:hasCode=\"false\"\n";
  m += "      android:extractNativeLibs=\"true\" android:allowBackup=\"false\">\n";
  if (quest)
    m += "    <meta-data android:name=\"com.oculus.supportedDevices\" android:value=\"quest2|questpro|quest3|quest3s\"/>\n";
  // The engine is the app: NativeActivity loads libCatRuntime.so. It takes the screen's changes
  // itself (no restart on rotating).
  m += "    <activity android:name=\"android.app.NativeActivity\" android:exported=\"true\"\n";
  m += "        android:label=\"" + XmlEscape(request.Title) + "\"\n";
  m += "        android:configChanges=\"orientation|screenSize|screenLayout|keyboard|keyboardHidden|navigation|uiMode|density\"\n";
  m += std::string("        android:screenOrientation=\"") + (quest ? "landscape" : "sensorLandscape") + "\"\n";
  m += "        android:launchMode=\"singleTask\" android:resizeableActivity=\"false\"\n";
  m += "        android:theme=\"@android:style/Theme.Black.NoTitleBar.Fullscreen\">\n";
  m += "      <meta-data android:name=\"android.app.lib_name\" android:value=\"CatRuntime\"/>\n";
  m += "      <intent-filter>\n";
  m += "        <action android:name=\"android.intent.action.MAIN\"/>\n";
  m += "        <category android:name=\"android.intent.category.LAUNCHER\"/>\n";
  if (quest)
    m += "        <category android:name=\"com.oculus.intent.category.VR\"/>\n";
  m += "      </intent-filter>\n";
  m += "    </activity>\n";
  m += "  </application>\n";
  m += "</manifest>\n";
  return m;
}

// The key it's signed with: Android's debug key (~/.android/debug.keystore, made like Android
// Studio makes it when there's none).
fs::path DebugKeystore(const AndroidTools &tools, std::string &error) {
#if defined(_WIN32)
  const char *home = std::getenv("USERPROFILE");
#else
  const char *home = std::getenv("HOME");
#endif
  const fs::path keystore = fs::path(home ? home : ".") / ".android/debug.keystore";
  std::error_code ec;
  if (fs::exists(keystore, ec))
    return keystore;
  fs::create_directories(keystore.parent_path(), ec);
  std::string output;
  if (!Run(tools.Keytool,
           {"-genkeypair", "-keystore", keystore.string(), "-storepass", "android", "-alias", "androiddebugkey",
            "-keypass", "android", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname",
            "CN=Android Debug,O=Android,C=US"},
           output)) {
    error = "couldn't make a debug key: " + output;
    return {};
  }
  return keystore;
}

// The last few lines a tool printed (its error), for the Console.
std::string Tail(const std::string &output) {
  size_t start = output.size(), lines = 0;
  while (start > 0 && lines < 6)
    if (output[--start] == '\n')
      ++lines;
  std::string tail = output.substr(start);
  while (!tail.empty() && (tail.front() == '\n' || tail.front() == '\r'))
    tail.erase(tail.begin());
  return tail;
}

} // namespace

class AndroidPlatform : public CatBuild::Platform {
public:
  std::vector<CatBuild::Target> GetTargets(const CatBuild::Host &host) override {
    const AndroidTools tools = FindAndroidTools();
    std::vector<CatBuild::Target> targets;
    for (const TargetSpec &spec : kTargets) {
      CatBuild::Target t;
      t.Architecture = spec.Abi;
      t.Device = spec.Device;
      t.DisplayName = spec.DisplayName;
      // Vulkan only. Scripts are built by the editor with the NDK's clang, against the engine's
      // Android script core.
      t.Renderers = {"Vulkan"};
      t.Scripts = true;
      const Runtime runtime = FindRuntime(host.EngineRoot, spec.Abi);
      CatBuild::ScriptToolchain &tc = t.Toolchain;
      tc.Compiler = tools.Clang.string();
      tc.Nm = tools.Nm.string();
      tc.CompileFlags = {"--target=" + AbiTriple(spec.Abi) + std::to_string(kMinSdk), "-DANDROID"};
      tc.LinkFlags = {"--target=" + AbiTriple(spec.Abi) + std::to_string(kMinSdk), "-stdlib=libc++"};
      for (const fs::path &include : DepFolders(runtime.Deps, "include"))
        tc.CompileFlags.push_back("-I" + include.string());
      for (const fs::path &lib : DepFolders(runtime.Deps, "lib"))
        tc.LinkFlags.push_back("-L" + lib.string());
      tc.ScriptCore = runtime.ScriptCore;
      std::error_code ec;
      if (tools.Clang.empty() || !fs::exists(tools.Clang, ec))
        tc.Missing = "the Android NDK's clang++";
      else if (!runtime.Library.empty() && runtime.ScriptCore.empty())
        tc.Missing = "the engine's Android build has no script core: build it again (build-android.sh)";
      t.Requirements = {std::string("Android 10 or newer (") + spec.Abi + ")", "A Vulkan 1.3 GPU"};
      if (std::string(spec.Device) == "Quest")
        t.Requirements.push_back("Meta Quest 2, Pro, 3 or 3S");
      else if (std::string(spec.Abi) == "x86_64")
        t.Requirements.push_back("An emulator with Vulkan 1.3 (the host GPU)");
      if (!tools.Complete()) {
        t.Available = false;
        t.Unavailable = "missing " + tools.Missing;
      } else if (FindRuntime(host.EngineRoot, spec.Abi).Library.empty()) {
        t.Available = false;
        t.Unavailable = std::string("the engine isn't built for Android ") + spec.Abi + " (" +
                        (host.EngineRoot / "build-android" / spec.Abi).string() + ": see CatBuild-Android's README)";
      }
      targets.push_back(std::move(t));
    }
    return targets;
  }

  CatBuild::Result Build(const CatBuild::Request &request) override {
    CatBuild::Result result;
    auto fail = [&](const std::string &why) {
      result.Succeeded = false;
      result.Error = why;
      return result;
    };
    auto step = [&](const std::string &what) {
      if (request.Step)
        request.Step(what);
    };
    const std::string abi = request.Architecture.empty() ? kTargets.front().Abi : request.Architecture;
    std::error_code ec0;
    const bool quest = request.Device == "Quest";

    // ---- What goes in: everything must be there before anything is written ----
    const AndroidTools tools = FindAndroidTools();
    if (!tools.Complete())
      return fail("missing " + tools.Missing);
    const Runtime runtime = FindRuntime(request.EngineRoot, abi);
    if (runtime.Library.empty())
      return fail("the engine isn't built for Android " + abi + " (see CatBuild-Android's README)");
    // Scripts: the editor built them for this ABI (the target's ScriptToolchain), and read their classes.
    const bool scripts = !request.ScriptsLibrary.empty();
    if (scripts && request.ScriptLayouts.empty())
      return fail("the scripts weren't built for Android (this engine's editor is too old for this build platform)");
    if (scripts && (request.ScriptCoreLibrary.empty() || !fs::exists(request.ScriptCoreLibrary, ec0)))
      return fail("the engine's Android build has no script core: build it again (build-android.sh)");
    std::string error;
    const fs::path keystore = DebugKeystore(tools, error);
    if (keystore.empty())
      return fail(error);

    // ---- Shaders: compiled now, into the engine's library ----
    step("Compiling shaders");
    CatEngine::ShaderPack::Pack pack;
    const ShaderReport shaders = CompileShaders(request, pack);
    if (!shaders.Error.empty())
      return fail(shaders.Error);
    result.Notes.push_back(std::to_string(shaders.Compiled) + " shader stages compiled into the game (" +
                           std::to_string(request.Shaders.size()) + " shaders, " + std::to_string(pack.Files.size()) +
                           " shader files)");
    for (const std::string &skipped : shaders.Skipped)
      result.Notes.push_back("Shader left out (it doesn't compile): " + skipped);

    // ---- The folder: a fresh one (only ever replacing a previous build) ----
    std::error_code ec;
    const fs::path folder = request.OutputDirectory / request.Name;
    const fs::path apk = folder / (request.Name + ".apk");
    if (fs::exists(folder, ec)) {
      if (!fs::exists(folder / ".build/AndroidManifest.xml", ec) && !fs::is_empty(folder, ec))
        return fail(folder.string() + " already exists and isn't a game build: pick another folder");
      fs::remove_all(folder, ec);
      if (ec)
        return fail("couldn't replace the previous build: " + ec.message());
    }
    const fs::path stage = folder / ".build";
    const fs::path assets = stage / "assets", libs = stage / "apk/lib" / abi;

    try {
      size_t files = 0;
      fs::create_directories(assets);
      fs::create_directories(libs);

      // ---- The native libraries ----
      step("Copying the engine");
      const fs::path engine = libs / "libCatRuntime.so";
      fs::copy_file(runtime.Library, engine);
      ++files;
      const fs::path cxx = tools.NdkSysrootLib / AbiTriple(abi) / "libc++_shared.so";
      if (!fs::exists(cxx, ec))
        return fail("the NDK has no libc++_shared.so for " + abi + " (" + cxx.string() + ")");
      fs::copy_file(cxx, libs / "libc++_shared.so");
      ++files;
      // What a library links besides the system and what's copied here (the engine's XR, or a
      // package's scripts: libopenxr_loader.so): from the engine's Android deps.
      auto includeNeeded = [&](const fs::path &library, const std::string &whose) {
        std::string needed;
        if (!Run(tools.Readelf, {"-d", library.string()}, needed))
          return;
        std::istringstream lines(needed);
        for (std::string line; std::getline(lines, line);) {
          const size_t open = line.find("(NEEDED)");
          const size_t lb = line.find('['), rb = line.find(']');
          if (open == std::string::npos || lb == std::string::npos || rb == std::string::npos)
            continue;
          const std::string name = line.substr(lb + 1, rb - lb - 1);
          if (name == "libCatScriptCore.so" || name == "libc++_shared.so" || fs::exists(libs / name, ec))
            continue;
          for (const fs::path &dir : DepFolders(runtime.Deps, "lib"))
            if (fs::exists(dir / name, ec)) {
              fs::copy_file(dir / name, libs / name);
              result.Notes.push_back(whose + " library " + name + " included");
              ++files;
              break;
            }
        }
      };
      includeNeeded(runtime.Library, "The engine's");
      // The scripts and the script core they link to (by its name, libCatScriptCore.so).
      if (scripts) {
        fs::copy_file(request.ScriptCoreLibrary, libs / "libCatScriptCore.so");
        fs::copy_file(request.ScriptsLibrary, libs / "libCatScripts.so");
        includeNeeded(request.ScriptsLibrary, "Scripts'");
        fs::create_directories(assets / "Scripts");
        fs::copy_file(request.ScriptLayouts, assets / "Scripts/CatScripts.layouts");
        CopyTree(request.ScriptCoreHeaders, assets / "Scripts/ScriptCore",
                 [](const fs::path &rel, bool dir) { return !dir && rel.extension() != ".h" && rel.extension() != ".hpp"; },
                 files);
        files += 3;
      }
      // The physics engines: their libraries as lib*.so (the only names Android installs), their
      // manifests in the assets, naming them.
      std::vector<fs::path> stripped = {engine};
      if (scripts) {
        stripped.push_back(libs / "libCatScriptCore.so");
        stripped.push_back(libs / "libCatScripts.so");
      }
      if (fs::exists(runtime.Physics, ec)) {
        fs::create_directories(assets / "Physics");
        for (const auto &entry : fs::directory_iterator(runtime.Physics)) {
          if (entry.path().extension() != ".physics")
            continue;
          std::string manifest = ReadText(entry.path()), library;
          const size_t at = manifest.find("Library=");
          if (at == std::string::npos)
            continue;
          const size_t end = manifest.find('\n', at);
          library = manifest.substr(at + 8, end == std::string::npos ? std::string::npos : end - at - 8);
          const fs::path source = runtime.Physics / library;
          if (!fs::exists(source, ec))
            continue;
          const std::string installed = "libCatPhysics" + entry.path().stem().string() + ".so";
          fs::copy_file(source, libs / installed);
          stripped.push_back(libs / installed);
          manifest.replace(at + 8, library.size(), installed);
          WriteText(assets / "Physics" / entry.path().filename(), manifest);
          files += 2;
        }
      }
      if (request.Release) {
        step("Stripping debug information");
        size_t done = 0;
        for (const fs::path &binary : stripped)
          done += Run(tools.Strip, {"--strip-debug", binary.string()}) ? 1 : 0;
        result.Notes.push_back(done == stripped.size() ? "Debug information stripped"
                                                       : "Couldn't strip debug information: the APK is larger");
      }
      // The shaders, into the engine's library (after stripping: strip drops what follows).
      step("Building the shaders into the engine");
      if (!CatEngine::ShaderPack::AppendTo(engine, pack))
        return fail("couldn't write the shaders into " + engine.string());

      // ---- The game and the engine's resources, as the APK's assets ----
      step("Copying the game's assets");
      CopyTree(request.EngineRoot / "Resources", assets / "Resources",
               [](const fs::path &rel, bool) {
                 const fs::path first = *rel.begin();
                 return first == "Tools" || first == "Shader" || rel.filename().string().ends_with("~");
               },
               files);
      fs::create_directories(assets / "Game");
      fs::copy_file(request.ProjectFile, assets / "Game" / request.ProjectFile.filename());
      const fs::path assetsRelative = fs::relative(request.AssetDirectory, request.ProjectDirectory);
      CopyTree(request.AssetDirectory, assets / "Game" / assetsRelative,
               [](const fs::path &rel, bool dir) {
                 for (const auto &part : rel)
                   if (part.string().starts_with(".")) // .capy .cache .clangd .editor .build
                     return true;
                 if (dir)
                   return false;
                 const std::string ext = rel.extension().string();
                 const std::string file = rel.filename().string();
                 return ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".tmp" || file == "compile_commands.json" ||
                        file.ends_with("~");
               },
               files);
      std::string game;
      game += "# Written by CatEngine's Build (Android " + abi + (quest ? ", Meta Quest" : "") +
              "): what the player plays, and where everything is (in the APK's assets).\n";
      game += "Name: \"" + request.Title + "\"\n";
      game += "Project: Game/" + request.ProjectFile.filename().string() + "\n";
      game += std::string("Device: ") + (quest ? "Quest" : "Phone") + "\n";
      if (scripts) {
        // (the libraries by name: the system loads them from the APK's lib/<abi>/)
        game += "Scripts: libCatScripts.so\n";
        game += "ScriptCore: libCatScriptCore.so\n";
        game += "ScriptCoreHeaders: Scripts/ScriptCore\n";
        game += "ScriptLayouts: Scripts/CatScripts.layouts\n";
      }
      WriteText(assets / "CatGame.yaml", game);
      // Every asset, for the app to unpack (its first line: this build, so a new one is unpacked
      // over the last).
      {
        std::vector<std::string> listed;
        for (const auto &entry : fs::recursive_directory_iterator(assets))
          if (entry.is_regular_file())
            listed.push_back(fs::relative(entry.path(), assets).generic_string());
        std::sort(listed.begin(), listed.end());
        std::string list = "# " + request.Name + ", built " +
                           std::to_string(std::chrono::duration_cast<std::chrono::seconds>(
                                              std::chrono::system_clock::now().time_since_epoch())
                                              .count()) +
                           "\n";
        for (const std::string &file : listed)
          list += file + "\n";
        WriteText(assets / "CatFiles.txt", list);
      }

      // ---- The APK ----
      const std::string package = PackageName(request.Name);
      WriteText(stage / "AndroidManifest.xml", Manifest(request, package, quest));
      std::string output;
      step("Packaging the APK");
      const fs::path unsigned_ = stage / "unsigned.apk", aligned = stage / "aligned.apk";
      if (!Run(tools.Aapt2,
               {"link", "-o", unsigned_.string(), "--manifest", (stage / "AndroidManifest.xml").string(), "-I",
                tools.AndroidJar.string(), "-A", assets.string(), "--min-sdk-version", std::to_string(kMinSdk),
                "--target-sdk-version", std::to_string(std::max(tools.Platform, kMinSdk)), "--version-code", "1",
                "--version-name", "1.0"},
               output))
        return fail("aapt2 couldn't make the APK:\n" + Tail(output));
      // The libraries, uncompressed (the JDK's jar: there on any host with a JDK).
      if (!Run(tools.Jar, {"--update", "--file", unsigned_.string(), "--no-manifest", "--no-compress", "-C",
                           (stage / "apk").string(), "lib"},
               output))
        return fail("couldn't add the libraries to the APK:\n" + Tail(output));
      if (!Run(tools.Zipalign, {"-f", "-p", "4", unsigned_.string(), aligned.string()}, output))
        return fail("zipalign failed:\n" + Tail(output));
      step("Signing the APK");
      if (!Run(tools.Apksigner, {"sign", "--ks", keystore.string(), "--ks-pass", "pass:android", "--key-pass",
                                 "pass:android", "--ks-key-alias", "androiddebugkey", "--out", apk.string(),
                                 aligned.string()},
               output))
        return fail("apksigner couldn't sign the APK:\n" + Tail(output));
      fs::remove(unsigned_, ec);
      fs::remove(aligned, ec);
      fs::remove(fs::path(apk.string() + ".idsig"), ec);

      result.Notes.push_back(std::to_string(files) + " files packaged");
      result.Notes.push_back(package + " (" + (quest ? "Meta Quest" : "phones and tablets") + ", " + abi +
                             "), signed with the debug key");
      result.Notes.push_back("Install it: adb install -r \"" + apk.string() + "\"");
    } catch (const std::exception &e) {
      return fail(std::string("couldn't write the build: ") + e.what());
    }

    result.Succeeded = true;
    result.Folder = folder;
    return result;
  }
};

} // namespace CatBuildAndroid

CATBUILD_DECLARE_PLATFORM(CatBuildAndroid::AndroidPlatform)
