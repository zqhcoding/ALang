// Sandbox display guard (macOS + Windows): under --sandbox-os the display
// grant decides whether a sandboxed program reaches the platform's window
// service. The probe opens a real window (macOS: an AppKit window loaded at
// run time; Windows: a user32 top-level window on the interactive desktop)
// and reports a display count of 1 when the window server accepted it. The
// driver
// builds two policies (display granted / withheld), runs this binary's
// probe mode inside the sandbox through `al --sandbox-os`, and asserts the
// probe outcome follows the grant: the withheld policy keeps the program
// from the window service, the granted policy lets the window through.
// A host without an interactive GUI session skips: an ungated probe failure
// proves nothing about the sandbox.
//
// Probe mode: argv[1] == "--probe-display" prints DISPLAY-COUNT=<n> and
// exits 0. The sandboxed interpreter starts the probe via os.spawn, so the
// grandchild inherits the platform sandbox.
//
// macOS uses AppKit and the Seatbelt backend; Windows uses user32 and the
// AppContainer backend. tests/run.sh skips this directory off macOS,
// tests/run.ps1 runs it on Windows only.

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#else
#include <mach-o/dyld.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include <unistd.h>
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

std::string CountLine(int count) { return "DISPLAY-COUNT=" + std::to_string(count); }

int CountFromOutput(const std::string &out) {
  const std::string marker = "DISPLAY-COUNT=";
  const size_t pos = out.find(marker);
  if (pos == std::string::npos) {
    return -1;
  }
  return std::atoi(out.c_str() + pos + marker.size());
}

#ifdef _WIN32

std::string WideToUtf8(const std::wstring &w) {
  if (w.empty()) {
    return std::string();
  }
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) {
    return std::string();
  }
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], n, nullptr, nullptr);
  return out;
}

std::string RealSelfPath() {
  wchar_t buf[MAX_PATH + 2] = {};
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH + 1);
  if (n == 0 || n >= MAX_PATH + 1) {
    return std::string();
  }
  std::string self = WideToUtf8(std::wstring(buf, n));
  for (char &ch : self) {
    if (ch == '\\') {
      ch = '/';
    }
  }
  return self;
}

// The probe loads user32 dynamically: a static import fails the DLL init
// inside the AppContainer before main runs (the same face the interpreter
// delayloads user32 for), while a dynamic load turns the denial into a
// clean zero - the probe starts, reports 0, and the driver's verdict
// reflects the policy instead of a process that never started.
int ProbeDisplayCount() {
  typedef HMODULE(WINAPI * LoadLibraryWFn)(LPCWSTR);
  typedef ATOM(WINAPI * RegisterClassWFn)(const WNDCLASSW *);
  typedef HWND(WINAPI * CreateWindowExWFn)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE,
                                           LPVOID);
  typedef LRESULT(WINAPI * DefWindowProcWFn)(HWND, UINT, WPARAM, LPARAM);
  typedef BOOL(WINAPI * DestroyWindowFn)(HWND);
  const HMODULE user32 = LoadLibraryW(L"user32.dll");
  if (user32 == nullptr) {
    return 0;
  }
  const RegisterClassWFn registerClass = reinterpret_cast<RegisterClassWFn>(GetProcAddress(user32, "RegisterClassW"));
  const CreateWindowExWFn createWindow = reinterpret_cast<CreateWindowExWFn>(GetProcAddress(user32, "CreateWindowExW"));
  const DefWindowProcWFn defWindowProc = reinterpret_cast<DefWindowProcWFn>(GetProcAddress(user32, "DefWindowProcW"));
  const DestroyWindowFn destroyWindow = reinterpret_cast<DestroyWindowFn>(GetProcAddress(user32, "DestroyWindow"));
  if (registerClass == nullptr || createWindow == nullptr || defWindowProc == nullptr || destroyWindow == nullptr) {
    return 0;
  }
  static const wchar_t *kProbeClass = L"alang_sbdisplay_probe";
  WNDCLASSW wc{};
  wc.lpfnWndProc = defWindowProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kProbeClass;
  if (registerClass(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    return 0;
  }
  HWND window = createWindow(0, kProbeClass, L"alang sandbox display probe", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                             CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, wc.hInstance, nullptr);
  if (window == nullptr) {
    return 0;
  }
  destroyWindow(window);
  return 1;
}

std::string SlurpCommand(const std::string &cmd) {
  // _popen hands the string to `cmd /c` verbatim, and cmd strips the first
  // and last quote characters of the whole /c string whenever more than one
  // quote pair appears - a command that starts with a quoted executable then
  // ends up parsed as an unquoted token with a trailing quote mark. The
  // documented workaround rides the whole line in one extra outer quote
  // pair, so the stripping lands on the wrapper.
  FILE *pipe = ::_popen(("\"" + cmd + "\"").c_str(), "r");
  if (pipe == nullptr) {
    return std::string();
  }
  std::string out;
  char buf[512];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), pipe)) > 0) {
    out.append(buf, n);
  }
  ::_pclose(pipe);
  return out;
}

std::string WriteFile(const std::string &path, const std::string &content) {
  FILE *f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    return std::string();
  }
  const size_t written = std::fwrite(content.data(), 1, content.size(), f);
  std::fclose(f);
  if (written != content.size()) {
    return std::string();
  }
  return path;
}

// The sandboxed interpreter reads its driver script and spawns the probe
// binary, so the policy must grant both the scratch dir and the dir that
// holds this binary (read includes execute). Forward slashes keep the JSON
// and the ALang literals free of escape sequences.
std::string MakePolicy(const std::string &dir, const std::string &selfDir, bool display) {
  const std::string path = dir + (display ? "/display.json" : "/plain.json");
  return WriteFile(path, "{\"version\":1,\"fs\":{\"read\":[\"" + dir + "\",\"" + selfDir + "\"],\"write\":[\"" + dir +
                           "\"]},\"net\":\"none\",\"display\":" + (display ? "true" : "false") + "}");
}

std::string MakeDriverScript(const std::string &dir, const std::string &self) {
  return WriteFile(dir + "/probe_driver.al",
                   "import os\n"
                   "import time\n"
                   "p = os.spawn([\"" +
                     self +
                     "\", \"--probe-display\"])\n"
                     "out = \"\"\n"
                     "while true {\n"
                     "    out = out + p.read()\n"
                     "    if p.exited() {\n"
                     "        out = out + p.read()\n"
                     "        break\n"
                     "    }\n"
                     "    time.sleep(0.05)\n"
                     "}\n"
                     "print(out)\n");
}

std::string OutputTail(const std::string &out) {
  const size_t keep = 300;
  if (out.size() <= keep) {
    return out;
  }
  return "..." + out.substr(out.size() - keep);
}

}  // namespace

int main(int argc, char **argv) {
  if (argc > 1 && std::strcmp(argv[1], "--probe-display") == 0) {
    std::printf("%s\n", CountLine(ProbeDisplayCount()).c_str());
    return 0;
  }

  // The driver runs from the repo root (the suite's working directory): the
  // interpreter binary is the sandbox vehicle and must exist. The command
  // lines go through cmd.exe via _popen, which resolves neither a relative
  // path nor a forward-slash form, so the binary rides as an absolute
  // backslash path.
  char cwdBuf[MAX_PATH];
  if (GetCurrentDirectoryA(MAX_PATH, cwdBuf) == 0) {
    std::printf("SKIP sandbox_display: cannot resolve the working directory\n");
    return 0;
  }
  const std::string al = std::string(cwdBuf) + "\\output\\bin\\al.exe";
  if (GetFileAttributesA(al.c_str()) == INVALID_FILE_ATTRIBUTES) {
    std::printf("SKIP sandbox_display: output\\bin\\al.exe not found (run from the repo root)\n");
    return 0;
  }

  char tmpRoot[MAX_PATH];
  if (GetTempPathA(MAX_PATH, tmpRoot) == 0) {
    std::printf("FAIL sandbox_display: cannot locate the temp root\n");
    return 1;
  }
  std::string dir = std::string(tmpRoot) + "alang_sbdisplay_" + std::to_string(GetCurrentProcessId());
  for (char &ch : dir) {
    if (ch == '\\') {
      ch = '/';
    }
  }
  if (CreateDirectoryA(dir.c_str(), nullptr) == 0 && GetLastError() != ERROR_ALREADY_EXISTS) {
    std::printf("FAIL sandbox_display: cannot create the scratch dir\n");
    return 1;
  }
  const std::string self = RealSelfPath();
  if (self.empty()) {
    std::printf("FAIL sandbox_display: cannot resolve the probe path\n");
    return 1;
  }

  // Skip on a session without an interactive desktop: session 0 (ssh and
  // service sessions) has no window station the display grant could write,
  // so the launcher fails closed there regardless of the grant and no
  // sandbox verdict is possible. A session with a desktop still proves it
  // through the ungated probe.
  DWORD sessionId = 0;
  if (ProcessIdToSessionId(GetCurrentProcessId(), &sessionId) && sessionId == 0) {
    std::printf(
      "SKIP sandbox_display: session 0 has no interactive desktop (the display grant needs an interactive session)\n");
    RemoveDirectoryA(dir.c_str());
    return 0;
  }
  const int ungated = CountFromOutput(SlurpCommand("\"" + self + "\" --probe-display"));
  if (ungated < 1) {
    std::printf("SKIP sandbox_display: no interactive desktop in this session (ungated probe failed)\n");
    RemoveDirectoryA(dir.c_str());
    return 0;
  }

  const std::string selfDir = self.substr(0, self.rfind('/'));
  const std::string withheldPolicy = MakePolicy(dir, selfDir, false);
  const std::string grantedPolicy = MakePolicy(dir, selfDir, true);
  if (withheldPolicy.empty() || grantedPolicy.empty()) {
    std::printf("FAIL sandbox_display: cannot write the policies\n");
    return 1;
  }
  const std::string driver = MakeDriverScript(dir, self);
  if (driver.empty()) {
    std::printf("FAIL sandbox_display: cannot write the driver script\n");
    return 1;
  }

  // stderr rides along: a sandboxed child's diagnostics (module cache
  // warnings, a failed spawn) would otherwise hide the missing marker.
  const std::string quotedAl = "\"" + al + "\"";
  const std::string withheldCmd = quotedAl + " --sandbox-os=" + withheldPolicy + " \"" + driver + "\" 2>&1";
  const std::string grantedCmd = quotedAl + " --sandbox-os=" + grantedPolicy + " \"" + driver + "\" 2>&1";
  const std::string withheldOut = SlurpCommand(withheldCmd);
  const std::string grantedOut = SlurpCommand(grantedCmd);
  const int withheld = CountFromOutput(withheldOut);
  const int granted = CountFromOutput(grantedOut);

  if (withheld != 0) {
    std::printf(
      "FAIL sandbox_display: the display-withheld sandbox must deny window creation (count %d)\n"
      "  withheld command: %s\n"
      "  withheld run tail: %s\n",
      withheld, withheldCmd.c_str(), OutputTail(withheldOut).c_str());
    return 1;
  }
  if (granted < 1) {
    // A session whose token cannot write the interactive window station's
    // DACL (ssh and service sessions) fails the launcher's display grant
    // with access denied - the session cannot verify the display grant at
    // all, so the shape records a skip instead of a defect.
    if (grantedOut.find("the display grant cannot write the window station entry") != std::string::npos &&
        grantedOut.find("(win32 error 5)") != std::string::npos) {
      std::printf(
        "SKIP sandbox_display: this session's token cannot write the window station DACL "
        "(verify in an interactive session)\n");
      return 0;
    }
    std::printf(
      "FAIL sandbox_display: the display-granted sandbox must keep window creation (count %d)\n"
      "  granted command: %s\n"
      "  granted run tail: %s\n",
      granted, grantedCmd.c_str(), OutputTail(grantedOut).c_str());
    return 1;
  }

  std::printf("PASS sandbox_display: withheld=%d granted=%d\n", withheld, granted);
  DeleteFileA(withheldPolicy.c_str());
  DeleteFileA(grantedPolicy.c_str());
  DeleteFileA(driver.c_str());
  RemoveDirectoryA(dir.c_str());
  return 0;
}

#else  // !_WIN32 (macOS)

std::string RealSelfPath() {
  char buf[4096];
  uint32_t size = sizeof(buf);
  if (_NSGetExecutablePath(buf, &size) != 0) {
    return std::string();
  }
  char resolved[4096];
  if (realpath(buf, resolved) == nullptr) {
    return std::string(buf);
  }
  return std::string(resolved);
}

// Opens a real AppKit window and reports whether the window server accepted
// it. AppKit loads at run time so the probe binary itself links nothing
// from the framework: a GUI program that reaches the window server creates
// its window here, and one that the sandbox keeps from the window server
// gets nothing.
int ProbeDisplayCount(void) {
  void *appKit = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY);
  if (appKit == nullptr) {
    return 0;
  }
  const id app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)((id)objc_getClass("NSApplication"),
                                                                 sel_registerName("sharedApplication"));
  if (app == nullptr) {
    return 0;
  }
  struct NSRectProbe {
    double x;
    double y;
    double width;
    double height;
  };
  const NSRectProbe contentRect = {0.0, 0.0, 200.0, 100.0};
  id window = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)((id)objc_getClass("NSWindow"), sel_registerName("alloc"));
  window = reinterpret_cast<id (*)(id, SEL, NSRectProbe, unsigned long, unsigned long, bool)>(objc_msgSend)(
    window, sel_registerName("initWithContentRect:styleMask:backing:defer:"), contentRect, 1, 2, false);
  if (window == nullptr) {
    return 0;
  }
  const long windowNumber = reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(window, sel_registerName("windowNumber"));
  reinterpret_cast<void (*)(id, SEL)>(objc_msgSend)(window, sel_registerName("close"));
  return windowNumber > 0 ? 1 : 0;
}

std::string SlurpCommand(const std::string &cmd) {
  FILE *pipe = ::popen(cmd.c_str(), "r");
  if (pipe == nullptr) {
    return std::string();
  }
  std::string out;
  char buf[512];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), pipe)) > 0) {
    out.append(buf, n);
  }
  ::pclose(pipe);
  return out;
}

std::string MakePolicy(const std::string &dir, bool display) {
  const std::string path = dir + (display ? "/display.json" : "/plain.json");
  FILE *f = std::fopen(path.c_str(), "w");
  if (f == nullptr) {
    return std::string();
  }
  std::fprintf(f, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"%s\"]},\"net\":\"none\",\"display\":%s}",
               dir.c_str(), display ? "true" : "false");
  std::fclose(f);
  return path;
}

// Writes the sandboxed driver script: it starts the probe as a managed child
// of the sandboxed interpreter and drains the child's pipe (spawnProcess
// would swallow the probe's stdout) into the driver's own stdout.
std::string MakeDriverScript(const std::string &dir, const std::string &self) {
  const std::string path = dir + "/probe_driver.al";
  FILE *f = std::fopen(path.c_str(), "w");
  if (f == nullptr) {
    return std::string();
  }
  std::fprintf(f,
               "import os\n"
               "import time\n"
               "p = os.spawn([\"%s\", \"--probe-display\"])\n"
               "out = \"\"\n"
               "while true {\n"
               "    out = out + p.read()\n"
               "    if p.exited() {\n"
               "        out = out + p.read()\n"
               "        break\n"
               "    }\n"
               "    time.sleep(0.05)\n"
               "}\n"
               "print(out)\n",
               self.c_str());
  std::fclose(f);
  return path;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc > 1 && std::strcmp(argv[1], "--probe-display") == 0) {
    std::printf("%s\n", CountLine(ProbeDisplayCount()).c_str());
    return 0;
  }

  // The driver runs from the repo root (the suite's working directory): the
  // interpreter binary is the sandbox vehicle and must exist.
  const std::string al = "output/bin/al";
  if (::access(al.c_str(), X_OK) != 0) {
    std::printf("SKIP sandbox_display: output/bin/al not found (run from the repo root)\n");
    return 0;
  }

  char dirTemplate[] = "/tmp/alang_sbdisplay.XXXXXX";
  if (::mkdtemp(dirTemplate) == nullptr) {
    std::printf("FAIL sandbox_display: cannot create the scratch dir\n");
    return 1;
  }
  // The policy paths and grants must be canonical: macOS /tmp and /var are
  // symlinks and the Seatbelt subpath filters compare resolved paths.
  char resolvedDir[4096];
  if (::realpath(dirTemplate, resolvedDir) == nullptr) {
    std::printf("FAIL sandbox_display: cannot canonicalize the scratch dir\n");
    return 1;
  }
  const std::string dir = resolvedDir;
  const std::string self = RealSelfPath();
  if (self.empty()) {
    std::printf("FAIL sandbox_display: cannot resolve the probe path\n");
    return 1;
  }

  // Skip on a host without a GUI session: the ungated probe decides.
  const int ungated = CountFromOutput(SlurpCommand(self + " --probe-display"));
  if (ungated < 1) {
    std::printf("SKIP sandbox_display: no GUI session on this host (ungated display count %d)\n", ungated);
    ::rmdir(dir.c_str());
    return 0;
  }

  const std::string withheldPolicy = MakePolicy(dir, false);
  const std::string grantedPolicy = MakePolicy(dir, true);
  if (withheldPolicy.empty() || grantedPolicy.empty()) {
    std::printf("FAIL sandbox_display: cannot write the policies\n");
    return 1;
  }

  // The probe runs as a managed child of the sandboxed interpreter; the
  // interpreter drains the child's pipe (spawnProcess would swallow it) and
  // forwards the marker line.
  const std::string driver = MakeDriverScript(dir, self);
  if (driver.empty()) {
    std::printf("FAIL sandbox_display: cannot write the driver script\n");
    return 1;
  }
  // stderr rides along: a sandboxed child's diagnostics (module cache
  // warnings, a failed spawn) would otherwise hide the missing marker.
  const std::string withheldOut = SlurpCommand(al + " --sandbox-os=" + withheldPolicy + " \"" + driver + "\" 2>&1");
  const std::string grantedOut = SlurpCommand(al + " --sandbox-os=" + grantedPolicy + " \"" + driver + "\" 2>&1");
  const int withheld = CountFromOutput(withheldOut);
  const int granted = CountFromOutput(grantedOut);

  // A program kept from the window server either reports no window or dies
  // inside the framework before it can report (no marker at all); both
  // outcomes are the denial the withheld policy must produce.
  if (withheld == 1) {
    std::printf("FAIL sandbox_display: the display-withheld sandbox must keep the program from the WindowServer\n");
    return 1;
  }
  if (granted < 1) {
    std::printf("FAIL sandbox_display: the display-granted sandbox must let a window through (count %d)\n", granted);
    return 1;
  }

  std::printf("PASS sandbox_display: withheld=%d granted=%d\n", withheld, granted);
  return 0;
}

#endif  // _WIN32
