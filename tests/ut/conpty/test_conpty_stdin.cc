// ConPTY stdin guard tests.
//
// Launches al.exe (the child under test) attached to a Windows pseudo-console
// (ConPTY), drives its stdin with real keystrokes, and asserts the results.
// These scenarios guard the console-input path that plain pipe-redirection
// tests cannot reach: under a pseudo-console the child's stdin is a pipe that
// the conpty parser consumes, so console APIs (CONIN$) are used instead.
//
// Scenarios:
//   miniread.al   record/pipe byte ordering: 'h','i' (records) then '\r' (pipe)
//   read3.al      per-key records across three readRaw(1) calls
//   readline.al   readLine blocks on unterminated keystrokes, then returns "hi"
//   readraw3.al   review #2: readRaw(3) accumulates across keystroke entries
//
// The al.exe path comes from $env:AL_TEST_BIN (set by tests/run.ps1); the repo
// root is located by walking up from it to the directory containing
// tests/ut/conpty. Runs only on Windows.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// --- Path discovery ---

static std::string PathJoin(const std::string &a, const std::string &b) {
  if (a.empty()) {
    return b;
  }
  char sep = (a.back() == '/' || a.back() == '\\') ? '\0' : '\\';
  return a + (sep ? "\\" : "") + b;
}

static std::string ExeDir() {
  char selfPath[MAX_PATH];
  DWORD len = GetModuleFileNameA(NULL, selfPath, sizeof(selfPath) - 1);
  if (len == 0) {
    return "";
  }
  selfPath[len] = '\0';
  std::string p(selfPath);
  size_t slash = p.find_last_of("/\\");
  return (slash == std::string::npos) ? "" : p.substr(0, slash);
}

static bool DirExists(const std::string &path) {
  DWORD attr = GetFileAttributesA(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Walk up from exeDir looking for the directory that contains tests/ut/conpty.
static std::string FindRepoRoot(const std::string &exeDir) {
  std::string dir = exeDir;
  for (;;) {
    if (DirExists(PathJoin(dir, "tests\\ut\\conpty"))) {
      return dir;
    }
    size_t slash = dir.find_last_of("/\\");
    if (slash == std::string::npos) {
      break;
    }
    std::string parent = dir.substr(0, slash);
    if (parent == dir) {
      break;
    }
    dir = parent;
  }
  return "";
}

static std::string FindALangBin() {
  const char *env = std::getenv("AL_TEST_BIN");
  if (env != nullptr && *env != '\0') {
    return env;
  }
  // Fallbacks for running the test standalone.
  std::string exeDir = ExeDir();
  std::string root = FindRepoRoot(exeDir);
  const char *candidates[] = {"output\\bin\\al.exe", "build\\lang\\Release\\al.exe", "build\\lang\\Debug\\al.exe"};
  for (const char *c : candidates) {
    std::string path = PathJoin(root, c);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
      return path;
    }
  }
  return "";
}

// --- Minimal ConPTY driver ---

struct Pty {
  HPCON hpc = NULL;
  HANDLE inWrite = NULL;
  HANDLE outRead = NULL;
  HANDLE hProcess = NULL;
  HANDLE readerThread = NULL;
  HANDLE outBufMutex = NULL;
  std::string outBuf;
};

static DWORD WINAPI PtyReaderThread(LPVOID p) {
  Pty *pty = static_cast<Pty *>(p);
  char buf[4096];
  for (;;) {
    DWORD r = 0;
    if (!ReadFile(pty->outRead, buf, sizeof(buf), &r, NULL)) {
      break;
    }
    if (r == 0) {
      break;
    }
    WaitForSingleObject(pty->outBufMutex, INFINITE);
    pty->outBuf.append(buf, r);
    ReleaseMutex(pty->outBufMutex);
  }
  return 0;
}

static bool PtyStart(const std::string &cmdLine, Pty *pty) {
  HANDLE inRead = NULL, inWrite = NULL, outRead = NULL, outWrite = NULL;
  SECURITY_ATTRIBUTES sa;
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  sa.lpSecurityDescriptor = NULL;
  if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
    fprintf(stderr, "[conpty] CreatePipe failed (%lu)\n", GetLastError());
    return false;
  }
  if (!SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0) ||
      !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0)) {
    fprintf(stderr, "[conpty] SetHandleInformation failed\n");
    return false;
  }

  COORD size = {40, 120};
  HPCON hpc = NULL;
  HRESULT hr = CreatePseudoConsole(size, inRead, outWrite, 0, &hpc);
  if (FAILED(hr)) {
    fprintf(stderr, "[conpty] CreatePseudoConsole failed (0x%08lX)\n", hr);
    return false;
  }

  HANDLE outWriteDup = NULL, inReadDup = NULL;
  if (!DuplicateHandle(GetCurrentProcess(), outWrite, GetCurrentProcess(), &outWriteDup, 0, TRUE,
                       DUPLICATE_SAME_ACCESS) ||
      !DuplicateHandle(GetCurrentProcess(), inRead, GetCurrentProcess(), &inReadDup, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
    fprintf(stderr, "[conpty] DuplicateHandle failed\n");
    return false;
  }

  STARTUPINFOEX si;
  PROCESS_INFORMATION pi;
  memset(&si, 0, sizeof(si));
  memset(&pi, 0, sizeof(pi));
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = inReadDup;
  si.StartupInfo.hStdOutput = outWriteDup;
  si.StartupInfo.hStdError = outWriteDup;

  SIZE_T sz = 0;
  InitializeProcThreadAttributeList(NULL, 1, 0, &sz);
  si.lpAttributeList = (PPROC_THREAD_ATTRIBUTE_LIST)malloc(sz);
  if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &sz)) {
    fprintf(stderr, "[conpty] InitializeProcThreadAttributeList failed\n");
    return false;
  }
  if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc, sizeof(hpc), NULL,
                                 NULL)) {
    fprintf(stderr, "[conpty] UpdateProcThreadAttribute failed\n");
    return false;
  }

  BOOL ok = CreateProcess(NULL, const_cast<char *>(cmdLine.c_str()), NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                          NULL, NULL, &si.StartupInfo, &pi);
  if (!ok) {
    fprintf(stderr, "[conpty] CreateProcess failed: %lu\n", GetLastError());
    return false;
  }

  CloseHandle(inRead);
  CloseHandle(outWrite);
  CloseHandle(inReadDup);
  CloseHandle(outWriteDup);

  pty->hpc = hpc;
  pty->inWrite = inWrite;
  pty->outRead = outRead;
  pty->hProcess = pi.hProcess;
  pty->outBufMutex = CreateMutexA(NULL, FALSE, NULL);
  pty->readerThread = CreateThread(NULL, 0, PtyReaderThread, pty, 0, NULL);
  CloseHandle(pi.hThread);
  return true;
}

static bool PtyWrite(Pty *pty, const char *s) {
  size_t total = 0;
  size_t len = strlen(s);
  while (total < len) {
    DWORD w = 0;
    if (!WriteFile(pty->inWrite, s + total, (DWORD)(len - total), &w, NULL) || w == 0) {
      return false;
    }
    total += w;
  }
  return true;
}

static void SleepMs(int ms) { Sleep((DWORD)ms); }

// Wait for the child to exit; returns its exit code (STILL_ACTIVE on timeout).
static DWORD PtyWait(Pty *pty, int timeoutMs) {
  DWORD wr = WaitForSingleObject(pty->hProcess, (DWORD)timeoutMs);
  if (wr != WAIT_OBJECT_0) {
    // Ctrl+C, then hard kill.
    PtyWrite(pty, "\x03");
    WaitForSingleObject(pty->hProcess, 2000);
    TerminateProcess(pty->hProcess, 1);
    WaitForSingleObject(pty->hProcess, 1000);
  }
  DWORD code = 0;
  GetExitCodeProcess(pty->hProcess, &code);
  WaitForSingleObject(pty->readerThread, 2000);
  CloseHandle(pty->readerThread);
  CloseHandle(pty->inWrite);
  CloseHandle(pty->outRead);
  CloseHandle(pty->outBufMutex);
  CloseHandle(pty->hProcess);
  CloseHandle(pty->hpc);
  return code;
}

static std::string PtyOutput(Pty *pty) {
  WaitForSingleObject(pty->outBufMutex, INFINITE);
  std::string s = pty->outBuf;
  ReleaseMutex(pty->outBufMutex);
  return s;
}

// --- Scenario runner ---

static bool RunScenario(const std::string &alBin, const std::string &scriptPath, const std::string &script,
                        const std::string &expected, int timeoutMs) {
  std::string cmdLine = "\"" + alBin + "\" \"" + scriptPath + "\"";
  Pty pty;
  if (!PtyStart(cmdLine, &pty)) {
    fprintf(stderr, "  [FAIL] could not launch child for %s\n", scriptPath.c_str());
    return false;
  }

  // Feed the keystroke script. '@' + number = sleep, '\' escapes; everything
  // else is a literal byte written to the console input.
  bool exitedBeforeEnter = false;
  size_t i = 0;
  while (i < script.size()) {
    char c = script[i];
    if (c == '@') {
      int val = 0;
      size_t j = i + 1;
      while (j < script.size() && script[j] >= '0' && script[j] <= '9') {
        val = val * 10 + (script[j] - '0');
        ++j;
      }
      if (j == i + 1) {
        PtyWrite(&pty, "@");
        ++i;
        continue;
      }
      SleepMs(val);
      i = j;
      continue;
    }
    if (c == '\\' && i + 1 < script.size()) {
      char esc = script[i + 1];
      char byte = 0;
      size_t adv = 2;
      if (esc == 'x') {
        int hi = -1, lo = -1;
        if (i + 2 < script.size() && script[i + 2] >= '0' && script[i + 2] <= '9') hi = script[i + 2] - '0';
        if (i + 3 < script.size() && script[i + 3] >= '0' && script[i + 3] <= '9') lo = script[i + 3] - '0';
        if (hi >= 0 && lo >= 0) {
          byte = (char)(hi * 16 + lo);
          adv = 4;
        } else {
          byte = 'x';
        }
      } else {
        switch (esc) {
          case 'e':
            byte = 27;
            break;
          case 'r':
            byte = '\r';
            break;
          case 'n':
            byte = '\n';
            break;
          case 't':
            byte = '\t';
            break;
          case '\\':
            byte = '\\';
            break;
          default:
            byte = esc;
            break;
        }
      }
      char one[2] = {byte, 0};
      if (byte == '\r' && expected == "READLINE_OK") {
        exitedBeforeEnter = WaitForSingleObject(pty.hProcess, 0) != WAIT_TIMEOUT;
      }
      PtyWrite(&pty, one);
      i += adv;
      continue;
    }
    size_t start = i;
    while (i < script.size() && script[i] != '@' && !(script[i] == '\\' && i + 1 < script.size())) {
      ++i;
    }
    if (i > start) {
      std::string chunk = script.substr(start, i - start);
      PtyWrite(&pty, chunk.c_str());
    }
  }

  DWORD exitCode = PtyWait(&pty, timeoutMs);
  std::string output = PtyOutput(&pty);

  if (exitedBeforeEnter) {
    fprintf(stderr, "  [FAIL] %s: readLine exited before Enter\n", scriptPath.c_str());
    return false;
  }
  if (output.find(expected) != std::string::npos) {
    printf("  [PASS] %s (exit=%lu)\n", scriptPath.c_str(), exitCode);
    return true;
  }
  printf("  [FAIL] %s: missing \"%s\" in output, exit=%lu\n", scriptPath.c_str(), expected.c_str(), exitCode);
  printf("    --- child output ---\n%s\n    --- end ---\n", output.c_str());
  return false;
}

// --- Main ---

int main() {
  printf("ConPTY stdin guard tests:\n");
  std::string alBin = FindALangBin();
  if (alBin.empty()) {
    fprintf(stderr, "  [FAIL] al.exe not found (set $env:AL_TEST_BIN)\n");
    return 1;
  }
  std::string root = FindRepoRoot(ExeDir());
  if (root.empty()) {
    // Fall back: resolve from AL_TEST_BIN.
    std::string exeDir = alBin;
    size_t slash = exeDir.find_last_of("/\\");
    if (slash != std::string::npos) {
      exeDir = exeDir.substr(0, slash);
    }
    root = FindRepoRoot(exeDir);
  }
  if (root.empty()) {
    fprintf(stderr, "  [FAIL] could not locate repo root (tests/ut/conpty)\n");
    return 1;
  }
  std::string conptyDir = PathJoin(root, "tests\\ut\\conpty");
  printf("  al.exe: %s\n", alBin.c_str());

  struct Case {
    const char *name;
    const char *script;
    const char *expected;
  };
  Case cases[] = {
    {"miniread.al", "@200h@200i@400\\r", "MINIREAD_OK"},
    {"read3.al", "@200a@200b@200c", "READ3_OK"},
    {"readline.al", "@200h@200i@400\\r", "READLINE_OK"},
    {"readraw3.al", "@200a@200b@200c", "READRAW3_OK"},
  };

  int passed = 0;
  int total = (int)(sizeof(cases) / sizeof(cases[0]));
  for (const Case &c : cases) {
    if (RunScenario(alBin, PathJoin(conptyDir, c.name), c.script, c.expected, 15000)) {
      ++passed;
    }
  }

  printf("\n%d/%d tests passed\n", passed, total);
  if (passed < total) {
    fprintf(stderr, "FAIL: %d tests failed\n", total - passed);
    return 1;
  }
  printf("ALL ConPTY stdin guard tests passed\n");
  return 0;
}
