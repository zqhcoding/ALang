#include "verify_cmd.h"
#include "vm/vm.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace lang {
namespace cli {

namespace {

struct Command {
  std::string id;
  std::string cmd;
  long long ms{0};
  unsigned long long seed{0};
};

std::string FieldString(const std::string &line, const char *name) {
  const std::string key = std::string("\"") + name + "\"";
  size_t pos = line.find(key);
  if (pos == std::string::npos) {
    return "";
  }
  pos = line.find(':', pos + key.size());
  if (pos == std::string::npos) {
    return "";
  }
  ++pos;
  while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
    ++pos;
  }
  if (pos >= line.size()) {
    return "";
  }
  if (line[pos] == '"') {
    ++pos;
    std::string out;
    while (pos < line.size() && line[pos] != '"') {
      if (line[pos] == '\\' && pos + 1 < line.size()) {
        ++pos;
      }
      out += line[pos++];
    }
    return out;
  }
  size_t end = pos;
  while (end < line.size() && line[end] != ',' && line[end] != '}' && line[end] != ' ' && line[end] != '\r' &&
         line[end] != '\n') {
    ++end;
  }
  return line.substr(pos, end - pos);
}

Command ParseCommand(const std::string &line) {
  Command c;
  c.id = FieldString(line, "id");
  c.cmd = FieldString(line, "cmd");
  c.ms = std::strtoll(FieldString(line, "ms").c_str(), nullptr, 10);
  c.seed = std::strtoull(FieldString(line, "seed").c_str(), nullptr, 10);
  return c;
}

std::string HandleCommand(vm::VM *vm, const Command &c, std::atomic<bool> *stop) {
  std::string idPart = "\"id\":" + (c.id.empty() ? std::string("null") : c.id);
  if (c.cmd == "hello" || c.cmd == "query") {
    return "{" + idPart + ",\"ok\":true,\"schemaVersion\":1,\"state\":" + vm->EffectivePolicyJson() + "}";
  }
  if (c.cmd == "advanceTime") {
    if (c.ms < 0) {
      return "{" + idPart + ",\"ok\":false,\"error\":\"negative ms\"}";
    }
    vm->AdvanceVirtualTime(c.ms);
    return "{" + idPart + ",\"ok\":true,\"monotonicNs\":" + std::to_string(vm->MonotonicNowNs()) + "}";
  }
  if (c.cmd == "pump" || c.cmd == "runUntilIdle") {
    vm->PumpVirtual();
    return "{" + idPart + ",\"ok\":true,\"monotonicNs\":" + std::to_string(vm->MonotonicNowNs()) + "}";
  }
  if (c.cmd == "setSeed") {
    vm->SetRandomSeed(c.seed);
    return "{" + idPart + ",\"ok\":true}";
  }
  if (c.cmd == "shutdown") {
    stop->store(true);
    return "{" + idPart + ",\"ok\":true}";
  }
  return "{" + idPart + ",\"ok\":false,\"error\":\"unknown command\"}";
}

}  // namespace

struct VerifyControlServer::Impl {
  vm::VM *vm{nullptr};
  std::string spec;
  std::atomic<bool> stop{false};
  std::thread thread;
#ifndef _WIN32
  int listenFd{-1};
  int clientFd{-1};
  int inFd{0};
  int outFd{1};
  bool closeIn{false};
  bool closeOut{false};
#else
  SOCKET listenSocket{INVALID_SOCKET};
  SOCKET clientSocket{INVALID_SOCKET};
#endif

  ~Impl() { Stop(); }

  void Serve(int inFd, int outFd, bool closeIn, bool closeOut) {
    std::string pending;
    char buf[4096];
    auto sendLine = [&](const std::string &line) {
#ifndef _WIN32
      std::string data = line + "\n";
      size_t off = 0;
      while (off < data.size()) {
        ssize_t n = write(outFd, data.data() + off, data.size() - off);
        if (n <= 0) {
          break;
        }
        off += static_cast<size_t>(n);
      }
#else
      std::string data = line + "\n";
      send(outFd, data.data(), static_cast<int>(data.size()), 0);
#endif
    };
    while (!stop.load()) {
#ifndef _WIN32
      ssize_t n = read(inFd, buf, sizeof(buf));
#else
      int n = recv(inFd, buf, static_cast<int>(sizeof(buf)), 0);
#endif
      if (n <= 0) {
        break;
      }
      pending.append(buf, static_cast<size_t>(n));
      for (;;) {
        size_t nl = pending.find('\n');
        if (nl == std::string::npos) {
          break;
        }
        std::string line = pending.substr(0, nl);
        pending.erase(0, nl + 1);
        while (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        if (line.empty()) {
          continue;
        }
        Command c = ParseCommand(line);
        sendLine(HandleCommand(vm, c, &stop));
      }
    }
#ifndef _WIN32
    if (closeIn && inFd >= 0) {
      close(inFd);
    }
    if (closeOut && outFd >= 0) {
      close(outFd);
    }
#endif
  }

  void Stop() {
    stop.store(true);
#ifndef _WIN32
    if (clientFd >= 0) {
      shutdown(clientFd, SHUT_RDWR);
      close(clientFd);
      clientFd = -1;
    }
    if (listenFd >= 0) {
      close(listenFd);
      listenFd = -1;
    }
#else
    if (clientSocket != INVALID_SOCKET) {
      closesocket(clientSocket);
      clientSocket = INVALID_SOCKET;
    }
    if (listenSocket != INVALID_SOCKET) {
      closesocket(listenSocket);
      listenSocket = INVALID_SOCKET;
    }
#endif
    if (thread.joinable()) {
      if (thread.get_id() != std::this_thread::get_id()) {
        thread.detach();
      }
    }
  }
};

VerifyControlServer::VerifyControlServer() : impl_(new Impl()) {}
VerifyControlServer::~VerifyControlServer() = default;

bool VerifyControlServer::Start(vm::VM *vm, const std::string &spec, std::string *error) {
  impl_->vm = vm;
  impl_->spec = spec;
  if (spec == "stdio") {
#ifndef _WIN32
    impl_->thread = std::thread([this] { impl_->Serve(0, 1, false, false); });
#else
    if (error != nullptr) {
      *error = "stdio control channel is not supported on Windows";
    }
    return false;
#endif
    return true;
  }
#ifndef _WIN32
  std::string path;
  int tcpPort = 0;
  if (spec.rfind("unix:", 0) == 0) {
    path = spec.substr(5);
  } else if (spec.rfind("tcp:", 0) == 0) {
    tcpPort = std::atoi(spec.substr(4).c_str());
  } else if (spec.rfind("127.0.0.1:", 0) == 0) {
    tcpPort = std::atoi(spec.substr(10).c_str());
  } else {
    // Bare path is treated as a Unix socket path.
    path = spec;
  }
  int listenFd = -1;
  if (tcpPort > 0) {
    listenFd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd < 0) {
      if (error != nullptr) {
        *error = "cannot create control socket";
      }
      return false;
    }
    int yes = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(tcpPort));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listenFd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || listen(listenFd, 1) != 0) {
      close(listenFd);
      if (error != nullptr) {
        *error = "cannot bind control socket";
      }
      return false;
    }
  } else {
    if (path.empty()) {
      if (error != nullptr) {
        *error = "missing control channel";
      }
      return false;
    }
    unlink(path.c_str());
    listenFd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenFd < 0) {
      if (error != nullptr) {
        *error = "cannot create unix control socket";
      }
      return false;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof(addr.sun_path)) {
      close(listenFd);
      if (error != nullptr) {
        *error = "control socket path too long";
      }
      return false;
    }
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    if (bind(listenFd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
      close(listenFd);
      if (error != nullptr) {
        *error = "cannot bind unix control socket";
      }
      return false;
    }
    chmod(path.c_str(), 0600);
    if (listen(listenFd, 1) != 0) {
      close(listenFd);
      if (error != nullptr) {
        *error = "cannot listen on control socket";
      }
      return false;
    }
  }
  impl_->listenFd = listenFd;
  impl_->thread = std::thread([this, listenFd] {
    int client = accept(listenFd, nullptr, nullptr);
    if (client < 0) {
      return;
    }
    impl_->clientFd = client;
    impl_->Serve(client, client, true, true);
  });
  return true;
#else
  if (error != nullptr) {
    *error = "control channel not implemented on this platform";
  }
  return false;
#endif
}

void VerifyControlServer::Stop() {
  if (impl_) {
    impl_->Stop();
  }
}

}  // namespace cli
}  // namespace lang
