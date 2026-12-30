// Unit tests for the permission broker client (runtime_support.cc):
// VM::ConnectPermissionBroker and VM::BrokerDecide. A scripted broker serves
// one connection on a UNIX domain socket and the client side runs in a forked
// child, because the fail-closed path terminates the process with exit code
// 125. The contract under test: the handshake must be acknowledged and must
// echo the policy digest, every locally allowed decision is forwarded to the
// broker, and a lost, rejecting or unresponsive broker denies instead of
// letting the call through. The broker side is written in C++ because the
// socket module offers no UNIX domain sockets. A governed interpreter must
// also hand the broker address to the interpreters it starts.

#include "vm/vm.h"

#if defined(_WIN32)
// The broker transport on Windows is a named pipe; this suite covers the
// UNIX domain socket transport only.
int main() { return 0; }
#else

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using lang::vm::VM;

namespace {

constexpr const char *kDigest = "0123456789abcdef";
constexpr const char *kDrop = "<drop>";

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

// Reads one newline-terminated message. Returns the partial text when the
// peer closes or the read times out first.
std::string ReadLine(int fd) {
  std::string line;
  char ch = 0;
  for (;;) {
    const ssize_t n = read(fd, &ch, 1);
    if (n <= 0) {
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

bool WriteLine(int fd, const std::string &line) {
  const std::string out = line + "\n";
  size_t off = 0;
  while (off < out.size()) {
    const ssize_t n = write(fd, out.data() + off, out.size() - off);
    if (n <= 0) {
      return false;
    }
    off += static_cast<size_t>(n);
  }
  return true;
}

// Serves exactly one connection and records what the client sent.
void ServeOnce(const std::string &path, const BrokerScript &script, BrokerRecord *record, std::promise<void> *ready) {
  const int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (lfd < 0) {
    ready->set_value();
    return;
  }
  struct sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
  unlink(path.c_str());
  if (bind(lfd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || listen(lfd, 1) != 0) {
    close(lfd);
    ready->set_value();
    return;
  }
  ready->set_value();
  const int cfd = accept(lfd, nullptr, nullptr);
  close(lfd);
  if (cfd < 0) {
    return;
  }
  struct timeval tv{};
  tv.tv_sec = 5;
  setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  record->hello = ReadLine(cfd);
  if (script.stall) {
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    close(cfd);
    return;
  }
  if (!script.helloReply.empty() && !WriteLine(cfd, script.helloReply)) {
    close(cfd);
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
  close(cfd);
}

// Handshake helper for the inherited-channel server: acknowledges with the
// digest the client sent, so nested runs that carry the same policy pass.
void Acknowledge(int fd, const std::string &hello) {
  const size_t key = hello.find("\"policyDigest\":\"");
  std::string digest;
  if (key != std::string::npos) {
    const size_t start = key + std::strlen("\"policyDigest\":\"");
    const size_t end = hello.find('"', start);
    if (end != std::string::npos) {
      digest = hello.substr(start, end - start);
    }
  }
  WriteLine(fd, "{\"ok\":true,\"policyDigest\":\"" + digest + "\"}");
}

// One client of the inherited-channel server: record the handshake and every
// request, allow each request, and finish when the client disconnects.
void ServeInheritedClient(int fd, std::vector<BrokerRecord> *records, std::mutex *recordsMutex,
                          std::atomic<int> *live) {
  struct timeval tv{};
  tv.tv_sec = 5;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  BrokerRecord record;
  record.hello = ReadLine(fd);
  Acknowledge(fd, record.hello);
  for (;;) {
    const std::string request = ReadLine(fd);
    if (request.empty()) {
      break;
    }
    record.requests.push_back(request);
    if (!WriteLine(fd, "{\"decision\":\"allow\"}")) {
      break;
    }
  }
  close(fd);
  std::lock_guard<std::mutex> guard(*recordsMutex);
  records->push_back(record);
  --*live;
}

// Client side, run in the forked child. Exit code 2 means the handshake was
// refused and the reason was written to the report pipe, 125 is the
// fail-closed termination, anything else encodes up to three BrokerDecide
// results as 10 + 100 * first + 10 * second + third.
int RunClient(const std::string &path, const std::string &digest, int reportFd, int decideCount) {
  lang::compiler::Code module;
  module.type = lang::compiler::CodeModule;
  module.name = "main";
  VM vm(std::vector<lang::compiler::Code>{module}, "<permission-broker-ut>");
  vm.SetEventFd(reportFd);
  std::string error;
  if (!vm.ConnectPermissionBroker(path, digest, &error)) {
    WriteLine(reportFd, "error:" + error);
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

struct ScenarioResult {
  int exitCode = -1;
  std::string report;
  BrokerRecord record;
  // Wall-clock seconds until the client child exited, measured before the
  // broker thread is joined (the stalled script outlives its client).
  double childSeconds = 0.0;
};

// Runs one broker script against one client child. `script` nullptr leaves
// the socket path unbound (the broker is unreachable).
ScenarioResult RunScenario(const std::string &dir, const char *socketName, const BrokerScript *script,
                           int decideCount) {
  const std::string path = dir + "/" + socketName;
  int fds[2];
  assert(pipe(fds) == 0);
  ScenarioResult result;
  std::promise<void> ready;
  std::thread broker;
  if (script != nullptr) {
    broker = std::thread(ServeOnce, path, *script, &result.record, &ready);
    ready.get_future().wait();
  }
  const pid_t pid = fork();
  assert(pid >= 0);
  const auto started = std::chrono::steady_clock::now();
  if (pid == 0) {
    close(fds[0]);
    std::_Exit(RunClient(path, kDigest, fds[1], decideCount));
  }
  close(fds[1]);
  char buf[512];
  ssize_t n = 0;
  while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
    result.report.append(buf, static_cast<size_t>(n));
  }
  close(fds[0]);
  int status = 0;
  assert(waitpid(pid, &status, 0) == pid);
  result.childSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  if (broker.joinable()) {
    broker.join();
  }
  unlink(path.c_str());
  result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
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

// The broker address is part of the inherited policy: a governed run hands
// --permission-broker to every interpreter it starts, and the nested run
// asks the same broker under its own pid. A governed parent script starts a
// nested interpreter that performs one gated write; the broker must see two
// handshakes with different pids, and the fs.write request must arrive on
// the nested run's connection. Needs a built interpreter (env AL_TEST_BIN
// or <repo>/output/bin/al); the scenario is skipped without one.
void InheritedChannelScenario(const std::string &dir) {
  const char *envBin = std::getenv("AL_TEST_BIN");
  const std::string al = envBin != nullptr && envBin[0] != '\0' ? envBin : "output/bin/al";
  if (access(al.c_str(), X_OK) != 0) {
    std::printf("  SKIP: inherited broker channel (%s not found; run from the repo root)\n", al.c_str());
    return;
  }
  char realAl[4096];
  assert(realpath(al.c_str(), realAl) != nullptr);
  const std::string parent = dir + "/parent.al";
  const std::string child = dir + "/nested.al";
  const std::string target = dir + "/nested_write.txt";
  const std::string sock = dir + "/inherited.sock";
  {
    std::ofstream out(parent);
    out << "import os\nimport sys\nh = os.spawnProcess(sys.executable, [sys.argv[1], sys.argv[2]])\n"
           "print(\"NESTED-RC\", h.wait())\n";
  }
  {
    std::ofstream out(child);
    out << "import fs\nimport sys\nfs.writeFile(sys.argv[1], \"x\")\nprint(\"NESTED-WROTE\")\n";
  }
  std::vector<BrokerRecord> records;
  std::mutex recordsMutex;
  std::atomic<int> live{0};
  std::promise<void> ready;
  std::thread acceptor([&]() {
    const int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) {
      ready.set_value();
      return;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock.c_str(), sizeof(addr.sun_path) - 1);
    unlink(sock.c_str());
    if (bind(lfd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || listen(lfd, 4) != 0) {
      close(lfd);
      ready.set_value();
      return;
    }
    ready.set_value();
    for (int served = 0; served < 2; ++served) {
      struct pollfd pfd{};
      pfd.fd = lfd;
      pfd.events = POLLIN;
      if (poll(&pfd, 1, 15000) <= 0) {
        break;
      }
      const int cfd = accept(lfd, nullptr, nullptr);
      if (cfd < 0) {
        break;
      }
      ++live;
      std::thread(ServeInheritedClient, cfd, &records, &recordsMutex, &live).detach();
    }
    close(lfd);
  });
  ready.get_future().wait();

  const std::string allowWrite = "--allow-fs-write=" + dir;
  const std::string broker = "--permission-broker=" + sock;
  const pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    const int nullFd = open("/dev/null", O_WRONLY);
    if (nullFd >= 0) {
      dup2(nullFd, 1);
      dup2(nullFd, 2);
    }
    execl(realAl, realAl, "--permission", "--allow-run=al", allowWrite.c_str(), broker.c_str(), parent.c_str(),
          child.c_str(), target.c_str(), static_cast<char *>(nullptr));
    std::_Exit(127);
  }
  int status = 0;
  bool exited = false;
  for (int i = 0; i < 200 && !exited; ++i) {
    const pid_t done = waitpid(pid, &status, WNOHANG);
    if (done == pid) {
      exited = true;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  for (int i = 0; i < 60 && live.load() > 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  acceptor.join();
  struct stat targetStat{};
  const bool written = stat(target.c_str(), &targetStat) == 0;
  unlink(sock.c_str());
  unlink(parent.c_str());
  unlink(child.c_str());
  unlink(target.c_str());
  assert(exited);
  assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  assert(written);
  std::lock_guard<std::mutex> guard(recordsMutex);
  assert(records.size() == 2);
  const bool firstIsParent = JsonInt(records[0].hello, "pid") == static_cast<long>(pid);
  const BrokerRecord &parentRecord = firstIsParent ? records[0] : records[1];
  const BrokerRecord &nestedRecord = firstIsParent ? records[1] : records[0];
  assert(JsonInt(parentRecord.hello, "pid") == static_cast<long>(pid));
  assert(JsonInt(nestedRecord.hello, "pid") > 0);
  assert(JsonInt(nestedRecord.hello, "pid") != static_cast<long>(pid));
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

int main() {
  // A child that exits while the broker writes must not kill the suite.
  std::signal(SIGPIPE, SIG_IGN);
  char tmpl[] = "/tmp/al_broker_ut_XXXXXX";
  const char *made = mkdtemp(tmpl);
  assert(made != nullptr);
  const std::string dir = made;

  // Acknowledged handshake with a matching digest echo; allow, audit and
  // deny come back in order and every decision carries the resource.
  {
    BrokerScript script;
    script.helloReply = std::string("{\"ok\":true,\"policyDigest\":\"") + kDigest + "\"}";
    script.replies = {"{\"decision\":\"allow\"}", "{\"decision\":\"audit\"}", "{\"decision\":\"deny\"}"};
    const ScenarioResult r = RunScenario(dir, "decide.sock", &script, 3);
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
    const ScenarioResult r = RunScenario(dir, "unknown.sock", &script, 1);
    assert(r.exitCode == 10 + 100 * 1);
    std::printf("  PASS: unknown decision text denies\n");
  }

  // The echoed digest must match the policy the run actually carries.
  {
    BrokerScript script;
    script.helloReply = "{\"ok\":true,\"policyDigest\":\"deadbeef\"}";
    const ScenarioResult r = RunScenario(dir, "digest.sock", &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker policy digest mismatch"));
    std::printf("  PASS: digest echo mismatch refuses the handshake\n");
  }

  // A reply without an acknowledgement is not a handshake.
  {
    BrokerScript script;
    script.helloReply = "{\"type\":\"hello\"}";
    const ScenarioResult r = RunScenario(dir, "noack.sock", &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker returned no handshake acknowledgement"));
    std::printf("  PASS: missing acknowledgement refuses the handshake\n");
  }

  // An explicit rejection refuses the run.
  {
    BrokerScript script;
    script.helloReply = "{\"ok\":false}";
    const ScenarioResult r = RunScenario(dir, "reject.sock", &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker rejected policy handshake"));
    std::printf("  PASS: explicit rejection refuses the handshake\n");
  }

  // A broker that closes before answering, or never answers, fails closed
  // within the handshake timeout instead of hanging startup.
  {
    BrokerScript script;
    const ScenarioResult r = RunScenario(dir, "closed.sock", &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker handshake failed"));
    std::printf("  PASS: closed handshake fails closed\n");
  }
  {
    BrokerScript script;
    script.stall = true;
    const ScenarioResult r = RunScenario(dir, "stalled.sock", &script, 0);
    assert(r.exitCode == 2);
    assert(Contains(r.report, "error:broker handshake failed"));
    assert(r.childSeconds < 3.0);
    std::printf("  PASS: unanswered handshake times out and fails closed\n");
  }

  // No listener at the endpoint.
  {
    const ScenarioResult r = RunScenario(dir, "missing.sock", nullptr, 0);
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
    const ScenarioResult r = RunScenario(dir, "drop.sock", &script, 1);
    assert(r.exitCode == 125);
    assert(Contains(r.report, "\"type\":\"broker_lost\""));
    assert(Contains(r.report, "\"type\":\"capability_denied\""));
    assert(Contains(r.report, "\"reason\":\"broker connection lost\""));
    std::printf("  PASS: broker loss mid-run denies and terminates\n");
  }

  unlink((dir + "/decide.sock").c_str());
  InheritedChannelScenario(dir);
  rmdir(dir.c_str());
  std::printf("PASS: permission broker client\n");
  return 0;
}
#endif
