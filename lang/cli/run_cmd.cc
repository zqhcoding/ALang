// `al run` subcommand: structured execution output for agent hosts
// (design/ai_affinity_plan.md section 3.1, ai_safety_plan.md section 7.1).
//
//   al run [--json] <script.al> [script-args...]
//
// The parent orchestrates two stages: a recovery-mode frontend parse
// collects diagnostics (with the stage error codes) before anything runs,
// then the script executes in a child interpreter with separate
// stdout/stderr capture. The JSON envelope carries diagnostics, streams,
// exit code, duration, and capability-audit events parsed from the child's
// stderr: one call hands the host every signal. The envelope is assembled
// by hand (the `al` binary does not link the LSP/cJSON stack).

#include "common/diagnostic.h"
#include "self_extract.h"

#ifndef _WIN32
#include <sys/wait.h>
#else
#include <thread>
#endif

namespace lang {
namespace cli {

namespace {

// JSON string escape (control chars, quote, backslash; non-ASCII passes as
// UTF-8 bytes).
std::string JsonEscape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += c;
        }
        break;
    }
  }
  return out;
}

std::string JsonString(const std::string &s) { return "\"" + JsonEscape(s) + "\""; }

// The language-server binary sits next to the interpreter (bin/al -> bin/als).
std::string AlsPath() {
  std::string exe = sfx::SelfExePath();
  size_t slash = exe.find_last_of("/\\");
  std::string dir = slash == std::string::npos ? std::string(".") : exe.substr(0, slash);
#ifdef _WIN32
  return dir + "\\als.exe";
#else
  return dir + "/als";
#endif
}

// Parse [CAPABILITY-AUDIT] event lines from child stderr into a JSON string
// array (each audit payload line is already a JSON object).
std::string CollectAuditEvents(const std::string &stderrText) {
  std::string out = "[";
  bool first = true;
  size_t pos = 0;
  static const char kMarker[] = "[CAPABILITY-AUDIT] ";
  while ((pos = stderrText.find(kMarker, pos)) != std::string::npos) {
    size_t start = pos + sizeof(kMarker) - 1;
    size_t end = stderrText.find('\n', start);
    std::string line = stderrText.substr(start, end == std::string::npos ? std::string::npos : end - start);
    while (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (!line.empty()) {
      if (!first) {
        out += ",";
      }
      out += line;
      first = false;
    }
    pos = start;
  }
  out += "]";
  return out;
}

// Capture a child process's stdout; returns the exit code. When eventText is
// requested the child receives an event-channel argument prepended to its
// options: fd 3 on POSIX (the dup2'd pipe) and an adopted Win32 handle on
// Windows, so the JSONL events come back over a dedicated pipe.
int CaptureChild(const std::string &exePath, const std::vector<std::string> &args, std::string *outText,
                 std::string *errText, std::string *eventText = nullptr) {
#ifndef _WIN32
  int outPipe[2];
  int errPipe[2];
  int eventPipe[2] = {-1, -1};
  if (pipe(outPipe) != 0 || pipe(errPipe) != 0 || (eventText != nullptr && pipe(eventPipe) != 0)) {
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    ::dup2(outPipe[1], STDOUT_FILENO);
    ::dup2(errPipe[1], STDERR_FILENO);
    if (eventText != nullptr) {
      ::dup2(eventPipe[1], 3);
    }
    for (int fd : {outPipe[0], outPipe[1], errPipe[0], errPipe[1], eventText != nullptr ? eventPipe[0] : -1,
                   eventText != nullptr ? eventPipe[1] : -1}) {
      if (fd >= 0 && fd != 0 && fd != 1 && fd != 2 && fd != 3) {
        ::close(fd);
      }
    }
    std::vector<std::string> childArgStrings;
    childArgStrings.push_back(exePath);
    if (eventText != nullptr) {
      childArgStrings.push_back("--event-fd=3");
    }
    for (const auto &a : args) {
      childArgStrings.push_back(a);
    }
    std::vector<char *> childArgv;
    for (const auto &a : childArgStrings) {
      childArgv.push_back(const_cast<char *>(a.c_str()));
    }
    childArgv.push_back(nullptr);
    execv(exePath.c_str(), childArgv.data());
    _exit(127);
  }
  ::close(outPipe[1]);
  ::close(errPipe[1]);
  if (eventText != nullptr) {
    ::close(eventPipe[1]);
  }
  int openOut = outPipe[0];
  int openErr = errPipe[0];
  int openEvent = eventText != nullptr ? eventPipe[0] : -1;
  while (openOut >= 0 || openErr >= 0 || openEvent >= 0) {
    if (openOut >= 0) {
      char buf[4096];
      ssize_t n = ::read(openOut, buf, sizeof(buf));
      if (n > 0) {
        outText->append(buf, static_cast<size_t>(n));
      } else {
        ::close(openOut);
        openOut = -1;
      }
    }
    if (openErr >= 0) {
      char buf[4096];
      ssize_t n = ::read(openErr, buf, sizeof(buf));
      if (n > 0) {
        errText->append(buf, static_cast<size_t>(n));
      } else {
        ::close(openErr);
        openErr = -1;
      }
    }
    if (openEvent >= 0) {
      char buf[4096];
      ssize_t n = ::read(openEvent, buf, sizeof(buf));
      if (n > 0) {
        eventText->append(buf, static_cast<size_t>(n));
      } else {
        ::close(openEvent);
        openEvent = -1;
      }
    }
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : (WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1);
#else
  SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE outRead = nullptr;
  HANDLE outWrite = nullptr;
  HANDLE errRead = nullptr;
  HANDLE errWrite = nullptr;
  HANDLE eventRead = nullptr;
  HANDLE eventWrite = nullptr;
  auto closePipes = [&] {
    for (HANDLE handle : {outRead, outWrite, errRead, errWrite, eventRead, eventWrite}) {
      if (handle != nullptr) {
        CloseHandle(handle);
      }
    }
  };
  if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0) ||
      !CreatePipe(&errRead, &errWrite, &sa, 0) || !SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0)) {
    closePipes();
    return -1;
  }
  if (eventText != nullptr &&
      (!CreatePipe(&eventRead, &eventWrite, &sa, 0) || !SetHandleInformation(eventRead, HANDLE_FLAG_INHERIT, 0))) {
    closePipes();
    return -1;
  }
  std::vector<std::string> childArgs;
  if (eventText != nullptr) {
    childArgs.push_back(std::string("--event-fd=handle:") +
                        std::to_string(reinterpret_cast<unsigned long long>(eventWrite)));
  }
  for (const auto &a : args) {
    childArgs.push_back(a);
  }
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = outWrite;
  si.hStdError = errWrite;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  std::string cmdline = "\"" + exePath + "\"";
  for (const auto &a : childArgs) {
    cmdline += " \"" + a + "\"";
  }
  PROCESS_INFORMATION pi{};
  if (!CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
    closePipes();
    return -1;
  }
  CloseHandle(outWrite);
  CloseHandle(errWrite);
  if (eventText != nullptr) {
    CloseHandle(eventWrite);
    eventWrite = nullptr;
  }
  auto drain = [](HANDLE pipe, std::string *text) {
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(pipe, buf, sizeof(buf), &n, nullptr) && n > 0) {
      text->append(buf, n);
    }
    CloseHandle(pipe);
  };
  std::thread errReader(drain, errRead, errText);
  std::thread eventReader;
  if (eventText != nullptr) {
    eventReader = std::thread(drain, eventRead, eventText);
  }
  drain(outRead, outText);
  errReader.join();
  if (eventText != nullptr) {
    eventReader.join();
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return static_cast<int>(code);
#endif
}

// Governance/budget flags forwarded verbatim to the child interpreter, so
// `al run --json --agent script.al` carries the child's audit events in the
// envelope. Matches the CLI option names (options.cc).
bool IsForwardedFlag(const std::string &arg) {
  static const char *const kPrefixes[] = {"--permission",
                                          "--permission-audit",
                                          "--allow-fs",
                                          "--deny-fs",
                                          "--allow-net",
                                          "--allow-env",
                                          "--allow-run",
                                          "--allow-native",
                                          "--no-native",
                                          "--allow-eval",
                                          "--no-eval",
                                          "--allow-signal",
                                          "--timeout-ms",
                                          "--timeout-hard",
                                          "--no-run",
                                          "--deny-net",
                                          "--deny-env",
                                          "--deny-native",
                                          "--allow-fs-read",
                                          "--allow-fs-write",
                                          "--allow-net-connect",
                                          "--allow-net-listen",
                                          "--allow-env-read",
                                          "--allow-env-write",
                                          "--allow-exit-handler",
                                          "--allow-terminal",
                                          "--allow-gc-collect",
                                          "--no-fs-read",
                                          "--no-fs-write",
                                          "--no-net-connect",
                                          "--no-net-listen",
                                          "--no-env-read",
                                          "--no-env-write",
                                          "--no-signal",
                                          "--no-exit-handler",
                                          "--no-terminal",
                                          "--no-gc-collect",
                                          "--stdout-diagnostics",
                                          "--tmp-root",
                                          "--bytecode-cache-dir",
                                          "--policy-locked",
                                          "--ignore-options-env",
                                          "--sandbox-os",
                                          "--fault-inject",
                                          "--watchdog-dump",
                                          "--deny-run",
                                          "--watchdog-dump-path",
                                          "--expect-policy-digest",
                                          "--permission-broker",
                                          "--verify-mode",
                                          "--verify-control",
                                          "--verify-seed",
                                          "--verify-epoch-ms"};
  for (const char *p : kPrefixes) {
    const size_t n = std::strlen(p);
    if (arg.compare(0, n, p) == 0 && (arg.size() == n || arg[n] == '=')) {
      return true;
    }
  }
  return arg == "-A" || arg == "--allow-all";
}

}  // namespace

int RunRunCommand(int argc, char **argv) {
  bool json = false;
  std::string script;
  std::vector<std::string> scriptArgs;
  std::vector<std::string> childFlags;
  for (int i = 0; i < argc; ++i) {
    const std::string arg = argv[i];
    if (!script.empty()) {
      scriptArgs.push_back(arg);
      continue;
    }
    if (arg == "--json") {
      json = true;
      continue;
    }
    if (arg == "--help" || arg == "-h") {
      std::fputs("usage: al run [--json] [governance flags] <script.al> [script-args...]\n", stdout);
      return 0;
    }
    if (IsForwardedFlag(arg)) {
      childFlags.push_back(arg);
      // Space-separated value forms take the next argument too (--allow-fs
      // PATH, --timeout-ms MS).
      static const char *const kValued[] = {"--allow-fs",
                                            "--deny-fs",
                                            "--allow-net",
                                            "--allow-env",
                                            "--allow-native",
                                            "--timeout-ms",
                                            "--allow-fs-read",
                                            "--allow-fs-write",
                                            "--allow-net-connect",
                                            "--allow-net-listen",
                                            "--allow-env-read",
                                            "--allow-env-write",
                                            "--deny-net",
                                            "--deny-env",
                                            "--deny-native",
                                            "--deny-run",
                                            "--tmp-root",
                                            "--bytecode-cache-dir",
                                            "--sandbox-os",
                                            "--fault-inject",
                                            "--watchdog-dump",
                                            "--watchdog-dump-path",
                                            "--expect-policy-digest",
                                            "--permission-broker",
                                            "--verify-control",
                                            "--verify-seed",
                                            "--verify-epoch-ms"};
      bool valued = false;
      for (const char *p : kValued) {
        if (arg == p) {
          valued = true;
          break;
        }
      }
      if (valued && i + 1 < argc) {
        childFlags.push_back(argv[++i]);
      }
      continue;
    }
    if (!arg.empty() && arg[0] == '-' && arg != "-") {
      std::fprintf(stderr, "al run: unsupported option '%s' (supported: --json + governance flags)\n", arg.c_str());
      return 2;
    }
    script = arg;
  }
  if (script.empty()) {
    std::fprintf(stderr, "al run: missing script path\n");
    return 2;
  }
  if (!json) {
    // Plain relay: execute in-place via exec so the terminal keeps its tty
    // semantics (the child IS the run).
    std::vector<char *> childArgv;
    childArgv.push_back(const_cast<char *>("al"));
    childArgv.push_back(const_cast<char *>(script.c_str()));
    for (const auto &a : scriptArgs) {
      childArgv.push_back(const_cast<char *>(a.c_str()));
    }
    childArgv.push_back(nullptr);
    execv(sfx::SelfExePath().c_str(), childArgv.data());
    std::fprintf(stderr, "al run: cannot exec interpreter\n");
    return 127;
  }

  const auto startClock = std::chrono::steady_clock::now();

  // Stage 1: recovery-mode diagnostics via the language-server check (same
  // pipeline as als --check --semantic; the JSON array embeds verbatim).
  std::string diagsJson = "[]";
  std::string alsErr;
  std::string alsOut;
  int alsCode = CaptureChild(AlsPath(), {"--check", script, "--semantic"}, &alsOut, &alsErr);
  bool hasErrors = false;
  {
    // Trim to the JSON array (als prints exactly one array; guard against
    // a missing binary).
    const auto first = alsOut.find('[');
    const auto last = alsOut.rfind(']');
    if (alsCode >= 0 && first != std::string::npos && last != std::string::npos && last >= first) {
      diagsJson = alsOut.substr(first, last - first + 1);
      hasErrors = alsCode != 0;
    }
  }

  int exitCode = -1;
  std::string stdoutText;
  std::string stderrText;
  std::string eventsJson = "[]";

  if (!hasErrors) {
    // Stage 2: run the script in a child interpreter with separate streams
    // (forwarded governance flags precede the script path). CaptureChild
    // prepends the event-channel argument on both platforms.
    std::vector<std::string> runArgs;
    for (const auto &f : childFlags) {
      runArgs.push_back(f);
    }
    runArgs.push_back(script);
    for (const auto &a : scriptArgs) {
      runArgs.push_back(a);
    }
    std::string eventText;
    exitCode = CaptureChild(sfx::SelfExePath(), runArgs, &stdoutText, &stderrText, &eventText);
    if (!eventText.empty()) {
      eventsJson = "[";
      bool firstEvent = true;
      size_t pos = 0;
      while (pos < eventText.size()) {
        size_t nl = eventText.find('\n', pos);
        std::string line = nl == std::string::npos ? eventText.substr(pos) : eventText.substr(pos, nl - pos);
        pos = nl == std::string::npos ? eventText.size() : nl + 1;
        while (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        if (!line.empty()) {
          if (!firstEvent) {
            eventsJson += ",";
          }
          eventsJson += line;
          firstEvent = false;
        }
      }
      eventsJson += "]";
    } else {
      eventsJson = CollectAuditEvents(stderrText);
    }
  }

  const auto durationMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startClock).count();
  const bool ok = !hasErrors && exitCode == 0;
  std::string out = "{\"ok\":" + std::string(ok ? "true" : "false");
  out += ",\"exitCode\":" + std::to_string(exitCode);
  out += ",\"diagnostics\":" + diagsJson;
  out += ",\"stdout\":" + JsonString(stdoutText);
  out += ",\"stderr\":" + JsonString(stderrText);
  out += ",\"durationMs\":" + std::to_string(durationMs);
  out += ",\"eventSchemaVersion\":1";
  out += ",\"events\":" + eventsJson;
  out += "}";
  std::fputs(out.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  return ok ? 0 : 1;
}

}  // namespace cli
}  // namespace lang
