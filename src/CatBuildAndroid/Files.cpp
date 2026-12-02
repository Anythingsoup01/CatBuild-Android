#include "CatBuildAndroid/Files.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace CatBuildAndroid {

void CopyTree(const fs::path &from, const fs::path &to, const std::function<bool(const fs::path &, bool)> &skip,
              size_t &files) {
  fs::create_directories(to);
  for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {
    const fs::path relative = fs::relative(it->path(), from);
    const bool directory = it->is_directory();
    if (skip(relative, directory)) {
      if (directory)
        it.disable_recursion_pending();
      continue;
    }
    const fs::path target = to / relative;
    if (directory)
      fs::create_directories(target);
    else if (it->is_regular_file()) {
      fs::create_directories(target.parent_path());
      fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing);
      ++files;
    }
  }
}

void WriteText(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary); // ('\n' line ends: it runs on Linux)
  out << text;
}

std::string ReadText(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void MakeExecutable(const fs::path &path) {
  std::error_code ec;
  fs::permissions(path,
                  fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                      fs::perms::others_exec,
                  ec);
}

fs::path FindProgram(const std::string &name) {
  const char *pathEnv = std::getenv("PATH");
  if (!pathEnv)
    return {};
#if defined(_WIN32)
  const char separator = ';';
  std::vector<std::string> extensions = {""};
  if (const char *pathExt = std::getenv("PATHEXT")) {
    std::stringstream ss(pathExt);
    for (std::string ext; std::getline(ss, ext, ';');)
      if (!ext.empty())
        extensions.push_back(ext);
  } else
    extensions.push_back(".exe");
#else
  const char separator = ':';
  const std::vector<std::string> extensions = {""};
#endif
  std::stringstream ss(pathEnv);
  std::error_code ec;
  for (std::string dir; std::getline(ss, dir, separator);) {
    if (dir.empty())
      continue;
    for (const std::string &ext : extensions) {
      const fs::path candidate = fs::path(dir) / (name + ext);
      if (fs::is_regular_file(candidate, ec))
        return candidate;
    }
  }
  return {};
}

namespace {
std::string Quote(const std::string &s) {
#if defined(_WIN32)
  return "\"" + s + "\""; // (Windows paths can't hold '"')
#else
  std::string quoted = "'";
  for (char c : s)
    quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
  return quoted + "'";
#endif
}
} // namespace

namespace {
bool RunTo(const fs::path &program, const std::vector<std::string> &arguments, const std::string &outputFile) {
  std::string command = Quote(program.string());
  for (const std::string &argument : arguments)
    command += " " + Quote(argument);
#if defined(_WIN32)
  command = "\"" + command + " >" + (outputFile.empty() ? std::string("NUL") : Quote(outputFile)) + " 2>&1\""; // (cmd /c strips the outer quotes)
#else
  command += " >" + (outputFile.empty() ? std::string("/dev/null") : Quote(outputFile)) + " 2>&1";
#endif
  return std::system(command.c_str()) == 0;
}
} // namespace

bool Run(const fs::path &program, const std::vector<std::string> &arguments) { return RunTo(program, arguments, ""); }

bool Run(const fs::path &program, const std::vector<std::string> &arguments, std::string &output) {
  const fs::path log = fs::temp_directory_path() / ("catbuild-android-" + std::to_string(std::rand()) + ".log");
  const bool ok = RunTo(program, arguments, log.string());
  output = ReadText(log);
  std::error_code ec;
  fs::remove(log, ec);
  return ok;
}

fs::path OwnLibrary() {
#if defined(_WIN32)
  HMODULE module = nullptr;
  wchar_t path[32768];
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCWSTR)(void *)&OwnLibrary, &module))
    if (const DWORD length = GetModuleFileNameW(module, path, 32768))
      return fs::path(std::wstring(path, length));
  return {};
#else
  Dl_info info{};
  if (dladdr((void *)&OwnLibrary, &info) && info.dli_fname)
    return fs::absolute(info.dli_fname);
  return {};
#endif
}

} // namespace CatBuildAndroid
