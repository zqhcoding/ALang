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

#ifdef _WIN32
namespace lang {
namespace cli {
namespace {
// The Windows SDK ships no sockaddr_un for its AF_UNIX support; this mirrors
// the POSIX layout the Winsock AF_UNIX provider expects (family plus a
// 108-byte endpoint path).
struct SockaddrUn {
  unsigned short family;
  char path[108];
};
// The Winsock AF_UNIX endpoint resolves the path with the ANSI code page, so
// a UTF-8 policy path crosses the code page before it lands in the address.
std::string Utf8ToNativePath(const std::string &u8) {
  const int wideLen = ::MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
  if (wideLen <= 0) {
    return u8;
  }
  std::wstring wide(static_cast<size_t>(wideLen), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, &wide[0], wideLen);
  const int nativeLen = ::WideCharToMultiByte(CP_ACP, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (nativeLen <= 0) {
    return u8;
  }
  std::string out(static_cast<size_t>(nativeLen), '\0');
  ::WideCharToMultiByte(CP_ACP, 0, wide.c_str(), -1, &out[0], nativeLen, nullptr, nullptr);
  while (!out.empty() && out.back() == '\0') {
    out.pop_back();
  }
  return out;
}
}  // namespace
}  // namespace cli
}  // namespace lang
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

// Shared line-serving loop body: one received chunk appends to pending,
// complete lines dispatch to HandleCommand and the reply is written back.
// The transport supplies chunk reads and line writes.
template <typename ReadChunk, typename WriteLine>
void ServeLines(vm::VM *vm, std::atomic<bool> *stop, ReadChunk readChunk, WriteLine writeLine) {
  std::string pending;
  char buf[4096];
  while (!stop->load()) {
    int n = readChunk(buf, sizeof(buf));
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
      writeLine(HandleCommand(vm, c, stop));
    }
  }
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
#else
  SOCKET listenSocket{INVALID_SOCKET};
  SOCKET clientSocket{INVALID_SOCKET};
  std::string unixPath;
#endif
  bool stdioMode{false};

  ~Impl() { Stop(); }

  // POSIX stdio form: JSON lines over inherited fds (0/1). Windows builds
  // never see this function - their stdio channel reads and writes the
  // process standard HANDLES through ServeStdHandles below, and the POSIX
  // read/write/close calls here do not exist under MSVC.
#ifndef _WIN32
  void Serve(int inFd, int outFd, bool closeIn, bool closeOut) {
    auto readChunk = [inFd](char *buf, int cap) -> int {
      ssize_t n = ::read(inFd, buf, static_cast<size_t>(cap));
      return n > 0 ? static_cast<int>(n) : -1;
    };
    auto writeLine = [outFd](const std::string &line) {
      std::string data = line + "\n";
      size_t off = 0;
      while (off < data.size()) {
        ssize_t n = ::write(outFd, data.data() + off, data.size() - off);
        if (n <= 0) {
          break;
        }
        off += static_cast<size_t>(n);
      }
    };
    ServeLines(vm, &stop, readChunk, writeLine);
    if (closeIn && inFd >= 0) {
      ::close(inFd);
    }
    if (closeOut && outFd >= 0) {
      ::close(outFd);
    }
  }
#endif

#ifdef _WIN32
  void ServeSocket(SOCKET sock) {
    auto readChunk = [sock](char *buf, int cap) -> int {
      int n = ::recv(sock, buf, cap, 0);
      return n > 0 ? n : -1;
    };
    auto writeLine = [sock](const std::string &line) {
      std::string data = line + "\n";
      ::send(sock, data.data(), static_cast<int>(data.size()), 0);
    };
    ServeLines(vm, &stop, readChunk, writeLine);
  }

  void ServeStdHandles(void) {
    HANDLE in = ::GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = ::GetStdHandle(STD_OUTPUT_HANDLE);
    auto readChunk = [in](char *buf, int cap) -> int {
      DWORD got = 0;
      if (!::ReadFile(in, buf, static_cast<DWORD>(cap), &got, nullptr) || got == 0) {
        return -1;
      }
      return static_cast<int>(got);
    };
    auto writeLine = [out](const std::string &line) {
      std::string data = line + "\n";
      DWORD written = 0;
      ::WriteFile(out, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    };
    ServeLines(vm, &stop, readChunk, writeLine);
  }
#endif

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
      ::shutdown(clientSocket, SD_BOTH);
      ::closesocket(clientSocket);
      clientSocket = INVALID_SOCKET;
    }
    if (listenSocket != INVALID_SOCKET) {
      ::closesocket(listenSocket);
      listenSocket = INVALID_SOCKET;
    }
    // Best-effort unlink of the unix endpoint: the file is held open while a
    // connection lives, so the delete can lose the race and the caller's
    // scratch cleanup removes the rest.
    if (!unixPath.empty()) {
      ::DeleteFileA(unixPath.c_str());
      unixPath.clear();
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
    // Windows stdio control channel: JSON lines on the process standard
    // handles (console or pipe forms both read/write through ReadFile and
    // WriteFile). The handles are not closed on stop.
    impl_->stdioMode = true;
    impl_->thread = std::thread([this] { impl_->ServeStdHandles(); });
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
  // Windows: tcp:PORT (loopback Winsock listener), unix:PATH (Winsock AF_UNIX
  // endpoint, Windows 10 1803 or newer) or stdio (standard handles).
  std::string unixPath;
  int tcpPort = 0;
  if (spec.rfind("unix:", 0) == 0) {
    unixPath = spec.substr(5);
  } else if (spec.rfind("tcp:", 0) == 0) {
    tcpPort = std::atoi(spec.substr(4).c_str());
  } else if (spec.rfind("127.0.0.1:", 0) == 0) {
    tcpPort = std::atoi(spec.substr(10).c_str());
  } else {
    if (error != nullptr) {
      *error = "control channel not supported on Windows (tcp:PORT, unix:PATH or stdio)";
    }
    return false;
  }
  WSADATA wsaData;
  if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
    if (error != nullptr) {
      *error = "cannot initialize Winsock for the control channel";
    }
    return false;
  }
  SOCKET listenSocket = INVALID_SOCKET;
  if (!unixPath.empty()) {
    // The endpoint is the socket file itself: a stale file from a previous
    // run must go before the bind, and Stop unlinks the file again. The
    // path rides in the sockaddr's endpoint field, whose size caps the path
    // length.
    SockaddrUn addr{};
    addr.family = AF_UNIX;
    const std::string native = Utf8ToNativePath(unixPath);
    if (native.empty() || native.size() >= sizeof(addr.path)) {
      if (error != nullptr) {
        *error = "the unix control socket path is missing or too long";
      }
      return false;
    }
    ::DeleteFileA(native.c_str());
    std::memcpy(addr.path, native.c_str(), native.size());
    listenSocket = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenSocket == INVALID_SOCKET) {
      if (error != nullptr) {
        *error = "cannot create the unix control socket (AF_UNIX needs Windows 10 1803 or newer)";
      }
      return false;
    }
    if (::bind(listenSocket, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 ||
        ::listen(listenSocket, 1) != 0) {
      ::closesocket(listenSocket);
      if (error != nullptr) {
        *error = "cannot bind the unix control socket";
      }
      return false;
    }
    impl_->unixPath = native;
  } else {
    listenSocket = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listenSocket == INVALID_SOCKET) {
      if (error != nullptr) {
        *error = "cannot create control socket";
      }
      return false;
    }
    int yes = 1;
    ::setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
    SOCKADDR_IN addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(tcpPort));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(listenSocket, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 ||
        ::listen(listenSocket, 1) != 0) {
      ::closesocket(listenSocket);
      if (error != nullptr) {
        *error = "cannot bind control socket";
      }
      return false;
    }
  }
  impl_->listenSocket = listenSocket;
  impl_->thread = std::thread([this, listenSocket] {
    SOCKET client = ::accept(listenSocket, nullptr, nullptr);
    if (client == INVALID_SOCKET) {
      return;
    }
    impl_->clientSocket = client;
    impl_->ServeSocket(client);
  });
  return true;
#endif
}

void VerifyControlServer::Stop() {
  if (impl_) {
    impl_->Stop();
  }
}

}  // namespace cli
}  // namespace lang
