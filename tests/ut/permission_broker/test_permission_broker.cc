// Unit tests for the permission broker client (runtime_support.cc):
// VM::ConnectPermissionBroker and VM::BrokerDecide. A scripted broker serves
// connections on a UNIX domain socket (a named pipe on Windows) and the client
// side runs in a child process of this executable, because the fail-closed
// path terminates the process with exit code 125. The contract under test:
// the handshake must be acknowledged and must echo the policy digest, every
// locally allowed decision is forwarded to the broker, and a lost, rejecting
// or unresponsive broker denies within a bounded time instead of letting the
// call through. A governed interpreter must also hand the broker address to
// the interpreters it starts. The broker side is written in C++ because the
// socket module offers no UNIX domain server.

#include "vm/vm.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using lang::vm::VM;

namespace {

constexpr const char *kDigest = "0123456789abcdef";
constexpr const char *kDrop = "<drop>";

#if defined(_WIN32)
using Conn = HANDLE;
using Listener = HANDLE;
// INVALID_HANDLE_VALUE is a reinterpret_cast expression, which MSVC rejects
// as a constant expression initializer.
const Conn kBadConn = INVALID_HANDLE_VALUE;
const Listener kBadListener = INVALID_HANDLE_VALUE;
const char *const kExeSuffix = ".exe";
#else
using Conn = int;
using Listener = int;
constexpr Conn kBadConn = -1;
constexpr Listener kBadListener = -1;
const char *const kExeSuffix = "";
#endif

std::string gSelfExe;

#if defined(_WIN32)
std::string WideToUtf8(const std::wstring &wide) {
  const int size =
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(size > 0 ? size : 0), '\0');
  if (size > 0) {
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), &out[0], size, nullptr, nullptr);
  }
  return out;
}

std::wstring Utf8ToWide(const std::string &utf8) {
  const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
  if (size > 0) {
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), &out[0], size);
  }
  return out;
}
#endif

std::string SelfExePath(const char *argv0) {
#if defined(_WIN32)
  std::wstring buf(32768, L'\0');
  const DWORD n = GetModuleFileNameW(nullptr, &buf[0], static_cast<DWORD>(buf.size()));
  return WideToUtf8(buf.substr(0, n));
#else
  char real[4096];
  if (realpath(argv0, real) != nullptr) {
    return real;
  }
  return argv0;
#endif
}

std::string MakeTempDir() {
#if defined(_WIN32)
  std::wstring base(MAX_PATH, L'\0');
  const DWORD n = GetTempPathW(MAX_PATH, &base[0]);
  const std::wstring dir = base.substr(0, n) + L"al_broker_ut_" + std::to_wstring(GetCurrentProcessId());
  std::error_code ec;
  std::filesystem::remove_all(std::filesystem::path(dir), ec);
  if (!CreateDirectoryW(dir.c_str(), nullptr)) {
    return std::string();
  }
  return WideToUtf8(dir);
#else
  char tmpl[] = "/tmp/al_broker_ut_XXXXXX";
  const char *made = mkdtemp(tmpl);
  return made != nullptr ? std::string(made) : std::string();
#endif
}

std::string JoinPath(const std::string &dir, const std::string &name) {
#if defined(_WIN32)
  // Both arguments are UTF-8; join through the wide path so the result stays
  // UTF-8 (the narrow path string conversion goes through the ANSI code
  // page, and the C++20 u8string result does not convert to std::string).
  const std::filesystem::path joined = std::filesystem::path(Utf8ToWide(dir)) / std::filesystem::path(Utf8ToWide(name));
  return WideToUtf8(joined.wstring());
#else
  return (std::filesystem::path(dir) / std::filesystem::path(name)).string();
#endif
}

std::string EndpointFor(const std::string &dir, int index) {
#if defined(_WIN32)
  return "\\\\.\\pipe\\al_broker_ut_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(index);
#else
  return dir + "/broker" + std::to_string(index) + ".sock";
#endif
}

// What the scripted broker answers. An empty helloReply closes the connection
// right after the hello; `stall` keeps the connection open without answering.
struct BrokerScript {
  std::string helloReply;
  bool stall = false;
  std::vector<std::string> replies;
};

// What the client sent, filled in by the broker thread.
struct BrokerRecord {
  std::string hello;
  std::vector<std::string> requests;
};

// Deadline of one accept on a listening endpoint.
constexpr int kAcceptTimeoutMs = 15000;

#if defined(_WIN32)

// One overlapped transfer on a pipe handle. Every pipe handle of this test
// is opened overlapped, so an accept can be bounded by a deadline; the
// transfers themselves wait for completion. Returns false when the deadline
// passes or the pipe ends.
bool PipeTransfer(HANDLE pipe, bool writing, void *buf, DWORD size, DWORD timeoutMs, DWORD *done) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (ov.hEvent == nullptr) {
    return false;
  }
  SetLastError(ERROR_SUCCESS);
  BOOL ok = writing ? WriteFile(pipe, buf, size, nullptr, &ov) : ReadFile(pipe, buf, size, nullptr, &ov);
  DWORD err = GetLastError();
  if (!ok && err != ERROR_IO_PENDING) {
    CloseHandle(ov.hEvent);
    return false;
  }
  if (!ok && WaitForSingleObject(ov.hEvent, timeoutMs) != WAIT_OBJECT_0) {
    CancelIo(pipe);
    DWORD ignored = 0;
    GetOverlappedResult(pipe, &ov, &ignored, TRUE);
    CloseHandle(ov.hEvent);
    return false;
  }
  ok = GetOverlappedResult(pipe, &ov, done, FALSE);
  CloseHandle(ov.hEvent);
  return ok;
}
#endif

bool ReadByte(Conn conn, char *ch) {
#if defined(_WIN32)
  DWORD got = 0;
  return PipeTransfer(conn, false, ch, 1, INFINITE, &got) && got == 1;
#else
  return read(conn, ch, 1) == 1;
#endif
}

bool WriteAll(Conn conn, const char *data, size_t size) {
#if defined(_WIN32)
  DWORD written = 0;
  return PipeTransfer(conn, true, const_cast<char *>(data), static_cast<DWORD>(size), INFINITE, &written) &&
         written == static_cast<DWORD>(size);
#else
  size_t off = 0;
  while (off < size) {
    const ssize_t n = write(conn, data + off, size - off);
    if (n <= 0) {
      return false;
    }
    off += static_cast<size_t>(n);
  }
  return true;
#endif
}

void CloseConn(Conn conn) {
#if defined(_WIN32)
  CloseHandle(conn);
#else
  close(conn);
#endif
}

void SetReceiveTimeout(Conn conn) {
#if !defined(_WIN32)
  struct timeval tv{};
  tv.tv_sec = 5;
  setsockopt(conn, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#else
  (conn);
#endif
}

// Reads one newline-terminated message. Returns the partial text when the
// peer closes or the read times out first.
std::string ReadLine(Conn conn) {
  std::string line;
  char ch = 0;
  for (;;) {
    if (!ReadByte(conn, &ch)) {
      return line;
    }
    if (ch == '\n') {
      return line;
    }
    line.push_back(ch);
    if (line.size() > 4096) {
      return line;
    }
  }
}

bool WriteLine(Conn conn, const std::string &line) {
  const std::string out = line + "\n";
  return WriteAll(conn, out.data(), out.size());
}

// Writes one line to the client's report descriptor, a C runtime file
// descriptor rather than a connection handle.
bool WriteReportLine(int fd, const std::string &line) {
#if defined(_WIN32)
  const std::string out = line + "\n";
  return _write(fd, out.data(), static_cast<unsigned int>(out.size())) == static_cast<int>(out.size());
#else
  return WriteLine(fd, line);
#endif
}

// Opens a listening endpoint. On Windows every call creates one more pipe
// instance, so a server that expects several connections opens one instance
// per connection up front; on UNIX one socket takes every connection.
Listener OpenListener(const std::string &endpoint) {
#if defined(_WIN32)
  return CreateNamedPipeA(endpoint.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0,
                          nullptr);
#else
  const int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (lfd < 0) {
    return kBadListener;
  }
  struct sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::strncpy(addr.sun_path, endpoint.c_str(), sizeof(addr.sun_path) - 1);
  unlink(endpoint.c_str());
  if (bind(lfd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || listen(lfd, 4) != 0) {
    close(lfd);
    return kBadListener;
  }
  return lfd;
#endif
}

// Closes a listening endpoint that took no client.
void CloseListener(Listener listener) {
  if (listener == kBadListener) {
    return;
  }
#if defined(_WIN32)
  CloseHandle(listener);
#else
  close(listener);
#endif
}

// Waits up to the deadline for one client and returns its connection. On
// Windows the connected pipe instance is the connection.
Conn Accept(Listener listener, int timeoutMs) {
#if defined(_WIN32)
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (ov.hEvent == nullptr) {
    return kBadConn;
  }
  if (ConnectNamedPipe(listener, &ov) || GetLastError() == ERROR_PIPE_CONNECTED) {
    CloseHandle(ov.hEvent);
    return listener;
  }
  bool connected = false;
  if (GetLastError() == ERROR_IO_PENDING &&
      WaitForSingleObject(ov.hEvent, static_cast<DWORD>(timeoutMs)) == WAIT_OBJECT_0) {
    DWORD ignored = 0;
    connected = GetOverlappedResult(listener, &ov, &ignored, FALSE) != FALSE;
  } else {
    CancelIo(listener);
    DWORD ignored = 0;
    GetOverlappedResult(listener, &ov, &ignored, TRUE);
  }
  CloseHandle(ov.hEvent);
  return connected ? listener : kBadConn;
#else
  struct pollfd pfd{};
  pfd.fd = listener;
  pfd.events = POLLIN;
  if (poll(&pfd, 1, timeoutMs) <= 0) {
    return kBadConn;
  }
  return accept(listener, nullptr, nullptr);
#endif
}

// Serves exactly one connection and records what the client sent.
void ServeOnce(const std::string &endpoint, const BrokerScript &script, BrokerRecord *record,
               std::promise<void> *ready) {
  const Listener listener = OpenListener(endpoint);
  if (listener == kBadListener) {
    ready->set_value();
    return;
  }
  ready->set_value();
  const Conn cfd = Accept(listener, kAcceptTimeoutMs);
  if (cfd == kBadConn) {
    CloseListener(listener);
    return;
  }
  SetReceiveTimeout(cfd);
  record->hello = ReadLine(cfd);
  if (script.stall) {
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    CloseConn(cfd);
    return;
  }
  if (!script.helloReply.empty() && !WriteLine(cfd, script.helloReply)) {
    CloseConn(cfd);
    return;
  }
  for (const std::string &reply : script.replies) {
    const std::string request = ReadLine(cfd);
    if (request.empty()) {
      break;
    }
    record->requests.push_back(request);
    if (reply == kDrop || !WriteLine(cfd, reply)) {
      break;
    }
  }
  CloseConn(cfd);
}

// Handshake helper for the inherited-channel server: acknowledges with the
// digest the client sent, so nested runs that carry the same policy pass.
void Acknowledge(Conn conn, const std::string &hello) {
  const size_t key = hello.find("\"policyDigest\":\"");
  std::string digest;
  if (key != std::string::npos) {
    const size_t start = key + std::strlen("\"policyDigest\":\"");
    const size_t end = hello.find('"', start);
    if (end != std::string::npos) {
      digest = hello.substr(start, end - start);
    }
  }
  WriteLine(conn, "{\"ok\":true,\"policyDigest\":\"" + digest + "\"}");
}

// One client of the inherited-channel server: record the handshake and every
// request, allow each request, and finish when the client disconnects.
void ServeInheritedClient(Conn conn, std::vector<BrokerRecord> *records, std::mutex *recordsMutex,
                          std::atomic<int> *live) {
  SetReceiveTimeout(conn);
  BrokerRecord record;
  record.hello = ReadLine(conn);
  Acknowledge(conn, record.hello);
  for (;;) {
    const std::string request = ReadLine(conn);
    if (request.empty()) {
      break;
    }
    record.requests.push_back(request);
    if (!WriteLine(conn, "{\"decision\":\"allow\"}")) {
      break;
    }
  }
  CloseConn(conn);
  std::lock_guard<std::mutex> guard(*recordsMutex);
  records->push_back(record);
  --*live;
}

// A started process: this executable in client mode, or an interpreter.
struct Child {
#if defined(_WIN32)
  HANDLE process = nullptr;
#else
  pid_t pid = -1;
#endif
  bool started = false;
};

#if defined(_WIN32)
// Command-line argument in the quoting form CreateProcessW parses.
std::string QuoteArg(const std::string &arg) {
  std::string out = "\"";
  size_t backslashes = 0;
  for (const char c : arg) {
    if (c == '\\') {
      ++backslashes;
      continue;
    }
    if (c == '"') {
      out.append(backslashes * 2 + 1, '\\');
    } else {
      out.append(backslashes, '\\');
    }
    backslashes = 0;
    out.push_back(c);
  }
  out.append(backslashes * 2, '\\');
  out.push_back('"');
  return out;
}
#endif

// Starts argv with the standard output and error discarded.
Child Spawn(const std::vector<std::string> &args) {
  Child child;
#if defined(_WIN32)
  std::string command;
  for (const std::string &arg : args) {
    if (!command.empty()) {
      command.push_back(' ');
    }
    command += QuoteArg(arg);
  }
  std::wstring wide = Utf8ToWide(command);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, &wide[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    return child;
  }
  CloseHandle(pi.hThread);
  child.process = pi.hProcess;
  child.started = true;
#else
  const pid_t pid = fork();
  if (pid == 0) {
    const int nullFd = open("/dev/null", O_WRONLY);
    if (nullFd >= 0) {
      dup2(nullFd, 1);
      dup2(nullFd, 2);
    }
    std::vector<char *> argv;
    for (const std::string &arg : args) {
      argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    execv(argv[0], argv.data());
    _exit(127);
  }
  child.pid = pid;
  child.started = pid > 0;
#endif
  return child;
}

// Waits for the child and returns its exit code, or -1.
int WaitChild(const Child &child) {
#if defined(_WIN32)
  if (WaitForSingleObject(child.process, INFINITE) != WAIT_OBJECT_0) {
    return -1;
  }
  DWORD code = static_cast<DWORD>(-1);
  GetExitCodeProcess(child.process, &code);
  CloseHandle(child.process);
  return static_cast<int>(code);
#else
  int status = 0;
  if (waitpid(child.pid, &status, 0) != child.pid || !WIFEXITED(status)) {
    return -1;
  }
  return WEXITSTATUS(status);
#endif
}

#if defined(_WIN32)
int ChildPid(const Child &child) { return static_cast<int>(GetProcessId(child.process)); }
#else
int ChildPid(const Child &child) { return static_cast<int>(child.pid); }
#endif

int OpenReportFd(const std::string &path) {
#if defined(_WIN32)
  const HANDLE h = CreateFileW(Utf8ToWide(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return -1;
  }
  return _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_WRONLY);
#else
  return open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
#endif
}

std::string ReadFileText(const std::string &path) {
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Client side, run in the child process. Exit code 2 means the handshake was
// refused and the reason was written to the report, 125 is the fail-closed
// termination, anything else encodes up to three BrokerDecide results as
// 10 + 100 * first + 10 * second + third.
int RunClient(const std::string &endpoint, const std::string &digest, int reportFd, int decideCount) {
  lang::compiler::Code module;
  module.type = lang::compiler::CodeModule;
  module.name = "main";
  VM vm(std::vector<lang::compiler::Code>{module}, "<permission-broker-ut>");
  vm.SetEventFd(reportFd);
  std::string error;
  if (!vm.ConnectPermissionBroker(endpoint, digest, &error)) {
    WriteReportLine(reportFd, "error:" + error);
    return 2;
  }
  int encoded = 10;
  int weight = 100;
  for (int i = 0; i < decideCount && i < 3; ++i) {
    encoded += vm.BrokerDecide("fs.read", "/probe") * weight;
    weight /= 10;
  }
  return encoded;
}

int ClientMain(int argc, char **argv) {
  if (argc != 6) {
    return 3;
  }
  const int reportFd = OpenReportFd(argv[4]);
  if (reportFd < 0) {
    return 3;
  }
  const int rc = RunClient(argv[2], argv[3], reportFd, std::atoi(argv[5]));
#if defined(_WIN32)
  _close(reportFd);
#else
  close(reportFd);
#endif
  return rc;
}

struct ScenarioResult {
  int exitCode = -1;
  std::string report;
  BrokerRecord record;
  // Wall-clock seconds until the client child exited, measured before the
  // broker thread is joined (the stalled script outlives its client).
  double childSeconds = 0.0;
};

// Runs one broker script against one client child. `script` nullptr leaves
// the endpoint unbound (the broker is unreachable).
ScenarioResult RunScenario(const std::string &endpoint, const std::string &reportPath, const BrokerScript *script,
                           int decideCount) {
  ScenarioResult result;
  std::promise<void> ready;
  std::thread broker;
  if (script != nullptr) {
    broker = std::thread(ServeOnce, endpoint, *script, &result.record, &ready);
    ready.get_future().wait();
  }
  const Child client = Spawn({gSelfExe, "--client", endpoint, kDigest, reportPath, std::to_string(decideCount)});
  assert(client.started);
  const auto started = std::chrono::steady_clock::now();
  result.exitCode = WaitChild(client);
  result.childSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  if (broker.joinable()) {
    broker.join();
  }
  result.report = ReadFileText(reportPath);
  return result;
}

bool Contains(const std::string &text, const char *needle) { return text.find(needle) != std::string::npos; }

bool Contains(const std::string &text, const std::string &needle) { return text.find(needle) != std::string::npos; }

// Numeric value of a JSON integer field in a message line, or -1.
long JsonInt(const std::string &line, const char *field) {
  const std::string key = std::string("\"") + field + "\":";
  const size_t at = line.find(key);
  if (at == std::string::npos) {
    return -1;
  }
  return atol(line.c_str() + at + key.size());
}

void WriteTextFile(const std::string &path, const std::string &text) {
  std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
  out << text;
}

// The broker address is part of the inherited policy: a governed run hands
// --permission-broker to every interpreter it starts, and the nested run
// asks the same broker under its own pid. A governed parent script starts a
// nested interpreter that performs one gated write; the broker must see two
// handshakes with different pids, and the fs.write request must arrive on
// the nested run's connection. Needs a built interpreter
// (output/bin/al[.exe] below the working directory); the scenario is skipped
// without one.
void InheritedChannelScenario(const std::string &dir) {
  const std::string al = std::string("output/bin/al") + kExeSuffix;
  if (!std::filesystem::exists(std::filesystem::u8path(al))) {
    std::printf("  SKIP: inherited broker channel (%s not found; run from the repo root)\n", al.c_str());
    return;
  }
#if !defined(_WIN32)
  char realAl[4096];
  assert(realpath(al.c_str(), realAl) != nullptr);
  const std::string alPath = realAl;
  const char *const alRule = "al";
#else
  const std::string alPath = al;
  const char *const alRule = "al.exe";
#endif
  const std::string parent = JoinPath(dir, "parent.al");
  const std::string child = JoinPath(dir, "nested.al");
  const std::string target = JoinPath(dir, "nested_write.txt");
  const std::string endpoint = EndpointFor(dir, 0);
  WriteTextFile(parent,
                "import os\nimport sys\nh = os.spawnProcess(sys.executable, [sys.argv[1], sys.argv[2]])\n"
                "print(\"NESTED-RC\", h.wait())\n");
  WriteTextFile(child, "import fs\nimport sys\nfs.writeFile(sys.argv[1], \"x\")\nprint(\"NESTED-WROTE\")\n");

  std::vector<BrokerRecord> records;
  std::mutex recordsMutex;
  std::atomic<int> live{0};
  std::promise<void> ready;
  // The governed run and the nested interpreter each open one connection.
  constexpr int kExpectedConnections = 2;
#if defined(_WIN32)
  // One pipe instance takes one client.
  constexpr int kListeners = kExpectedConnections;
#else
  // One socket takes every client.
  constexpr int kListeners = 1;
#endif
  std::thread acceptor([&]() {
    Listener instances[kListeners] = {kBadListener};
    bool connected[kListeners] = {};
    instances[0] = OpenListener(endpoint);
    int opened = instances[0] == kBadListener ? 0 : 1;
    ready.set_value();
    for (int served = 0; served < kExpectedConnections; ++served) {
#if defined(_WIN32)
      const int slot = served;
      if (slot >= opened) {
        break;
      }
#else
      const int slot = 0;
#endif
      const Conn cfd = Accept(instances[slot], kAcceptTimeoutMs);
      if (cfd == kBadConn) {
        break;
      }
      connected[slot] = true;
#if defined(_WIN32)
      // The next instance exists before this connection is served: the
      // client of a served connection cannot start the next client before
      // its handshake reply, so a listening instance is always available.
      if (slot + 1 < kListeners) {
        instances[slot + 1] = OpenListener(endpoint);
        if (instances[slot + 1] != kBadListener) {
          opened = slot + 2;
        }
      }
#endif
      ++live;
      std::thread(ServeInheritedClient, cfd, &records, &recordsMutex, &live).detach();
    }
    for (int i = 0; i < opened; ++i) {
      // A connected pipe instance is the connection itself; the serving
      // thread closes it.
      if (!connected[i]) {
        CloseListener(instances[i]);
      }
    }
  });
  ready.get_future().wait();

  const std::string allowWrite = "--allow-fs-write=" + dir;
  const std::string broker = "--permission-broker=" + endpoint;
  const Child run =
    Spawn({alPath, "--permission", std::string("--allow-run=") + alRule, allowWrite, broker, parent, child, target});
  assert(run.started);
  const int parentPid = ChildPid(run);
  const int exitCode = WaitChild(run);
  for (int i = 0; i < 60 && live.load() > 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  acceptor.join();
  const bool written = std::filesystem::exists(std::filesystem::u8path(target));
  assert(exitCode == 0);
  assert(written);
  std::lock_guard<std::mutex> guard(recordsMutex);
  assert(records.size() == 2);
  const bool firstIsParent = JsonInt(records[0].hello, "pid") == parentPid;
  const BrokerRecord &parentRecord = firstIsParent ? records[0] : records[1];
  const BrokerRecord &nestedRecord = firstIsParent ? records[1] : records[0];
  assert(JsonInt(parentRecord.hello, "pid") == parentPid);
  assert(JsonInt(nestedRecord.hello, "pid") > 0);
  assert(JsonInt(nestedRecord.hello, "pid") != parentPid);
  assert(Contains(nestedRecord.hello, "\"type\":\"hello\""));
  bool nestedWrite = false;
  for (const std::string &request : nestedRecord.requests) {
    if (Contains(request, "\"capability\":\"fs.write\"")) {
      nestedWrite = true;
    }
  }
  assert(nestedWrite);
  std::printf("  PASS: a nested interpreter asks the inherited broker under its own pid\n");
}

}  // namespace

int main(int argc, char **argv) {
  if (argc == 6 && std::strcmp(argv[1], "--client") == 0) {
    return ClientMain(argc, argv);
  }
#if !defined(_WIN32)
  // A child that exits while the broker writes must not kill the suite.
  std::signal(SIGPIPE, SIG_IGN);
#endif
  gSelfExe = SelfExePath(argv[0]);
  const std::string dir = MakeTempDir();
  assert(!dir.empty());
  const std::string report = JoinPath(dir, "report.txt");

  // Acknowledged handshake with a matching digest echo; allow, audit and
  // deny come back in order and every decision carries the resource.
  {
    BrokerScript script;
    script.helloReply = std::string("{\"ok\":true,\"policyDigest\":\"") + kDigest + "\"}";
    script.replies = {"{\"decision\":\"allow\"}", "{\"decision\":\"audit\"}", "{\"decision\":\"deny\"}"};
    const ScenarioResult r = RunScenario(EndpointFor(dir, 1), report, &script, 3);
    assert(r.exitCode == 10 + 100 * 0 + 10 * 2 + 1);
    assert(Contains(r.record.hello, "\"type\":\"hello\""));
    assert(Contains(r.record.hello, "\"schemaVersion\":1"));
    const std::string echoedDigest = std::string("\"policyDigest\":\"") + kDigest + "\"";
    assert(Contains(r.record.hello, echoedDigest));
    assert(r.record.requests.size() == 3);
    for (const std::string &request : r.record.requests) {
      assert(Contains(request, "\"type\":\"request\""));
      assert(Contains(request, "\"capability\":\"fs.read\""));
      assert(Contains(request, "\"resource\":\"/probe\""));
    }
    std::printf("  PASS: acknowledged handshake forwards every decision\n");
  }

  // A reply that names no known decision is a denial, never a grant.
  {
    BrokerScript script;
    script.helloReply = "{\"ack\":true}";
    script.replies = {"{}"};
    const ScenarioResult r = RunScenario(EndpointFor(dir, 2), report, &script, 1);
    assert(r.exitCode == 10 + 100 * 1);
    std::printf("  PASS: unknown decision text denies\n");
  }

  // The echoed digest must match the policy the run actually carries.
  {
    BrokerScript script;
    script.helloReply = "{\"ok\":true,\"policyDigest\":\"deadbeef\"}";
    const ScenarioResult r = RunScenario(EndpointFor(dir, 3), report, &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker policy digest mismatch"));
    std::printf("  PASS: digest echo mismatch refuses the handshake\n");
  }

  // A reply without an acknowledgement is not a handshake.
  {
    BrokerScript script;
    script.helloReply = "{\"type\":\"hello\"}";
    const ScenarioResult r = RunScenario(EndpointFor(dir, 4), report, &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker returned no handshake acknowledgement"));
    std::printf("  PASS: missing acknowledgement refuses the handshake\n");
  }

  // An explicit rejection refuses the run.
  {
    BrokerScript script;
    script.helloReply = "{\"ok\":false}";
    const ScenarioResult r = RunScenario(EndpointFor(dir, 5), report, &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker rejected policy handshake"));
    std::printf("  PASS: explicit rejection refuses the handshake\n");
  }

  // A broker that closes before answering, or never answers, fails closed
  // within the handshake timeout instead of hanging startup.
  {
    BrokerScript script;
    const ScenarioResult r = RunScenario(EndpointFor(dir, 6), report, &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker handshake failed"));
    std::printf("  PASS: closed handshake fails closed\n");
  }
  {
    BrokerScript script;
    script.stall = true;
    const ScenarioResult r = RunScenario(EndpointFor(dir, 7), report, &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker handshake failed"));
    assert(r.childSeconds < 3.0);
    std::printf("  PASS: unanswered handshake times out and fails closed\n");
  }

  // No listener at the endpoint.
  {
    const ScenarioResult r = RunScenario(EndpointFor(dir, 8), report, nullptr, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:cannot connect to permission broker"));
    std::printf("  PASS: unreachable broker refuses startup\n");
  }

  // A broker lost while a decision is pending denies the call, records the
  // loss and terminates the run.
  {
    BrokerScript script;
    script.helloReply = "{\"decision\":\"allow\"}";
    script.replies = {kDrop};
    const ScenarioResult r = RunScenario(EndpointFor(dir, 9), report, &script, 1);
    assert(r.exitCode == 125);
    assert(Contains(r.report, "\"type\":\"broker_lost\""));
    assert(Contains(r.report, "\"type\":\"capability_denied\""));
    assert(Contains(r.report, "\"reason\":\"broker connection lost\""));
    std::printf("  PASS: broker loss mid-run denies and terminates\n");
  }

  InheritedChannelScenario(dir);
  std::error_code ec;
  std::filesystem::remove_all(std::filesystem::u8path(dir), ec);
  std::printf("PASS: permission broker client\n");
  return 0;
}
