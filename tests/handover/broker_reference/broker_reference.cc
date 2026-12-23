// Reference permission broker for the verification runtime.
//
// The interpreter connects to a permission broker through
// --permission-broker=<socket path> and asks it about every call the static
// capability policy allows (SPEC 20.12, "Permission broker wire protocol").
// This program is a complete, minimal peer for that protocol on POSIX: it
// accepts the policy handshake, answers each decision request from a small
// command-line rule list and logs every request to stderr. A verification
// host can run it as is or use it as the working example for its own broker.
//
// ALang itself has no Unix domain socket interface, so this helper is the
// one handover asset written in C++ rather than ALang.
//
// usage: broker_reference <socket-path> [--max-connections N]
//                       [--deny <capability> <resource>]...
//   --max-connections N   exit after N client connections have closed
//   --deny CAP RESOURCE   answer "deny" when both fields match the request;
//                         "*" matches any value; unmatched requests are allowed

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct DenyRule {
  std::string capability;
  std::string resource;
};

std::vector<DenyRule> gDenyRules;
std::string gSocketPath;

// Value of a string field in a JSON object of the wire format (flat, one
// object per line). Returns an empty string when the field is absent.
std::string JsonField(const std::string &line, const char *name) {
  const std::string needle = std::string("\"") + name + "\":\"";
  const size_t at = line.find(needle);
  if (at == std::string::npos) {
    return "";
  }
  const size_t start = at + needle.size();
  const size_t end = line.find('"', start);
  return end == std::string::npos ? "" : line.substr(start, end - start);
}

bool Matches(const std::string &pattern, const std::string &value) { return pattern == "*" || pattern == value; }

bool IsDenied(const std::string &capability, const std::string &resource) {
  for (const DenyRule &rule : gDenyRules) {
    if (Matches(rule.capability, capability) && Matches(rule.resource, resource)) {
      return true;
    }
  }
  return false;
}

bool SendAll(int fd, const std::string &text) {
  size_t offset = 0;
  while (offset < text.size()) {
    const ssize_t written = write(fd, text.data() + offset, text.size() - offset);
    if (written <= 0) {
      return false;
    }
    offset += static_cast<size_t>(written);
  }
  return true;
}

// Reads one newline-terminated message. Returns false on EOF or error.
bool ReadLine(int fd, std::string *line) {
  line->clear();
  char ch = 0;
  while (true) {
    const ssize_t got = read(fd, &ch, 1);
    if (got <= 0) {
      return false;
    }
    if (ch == '\n') {
      return true;
    }
    line->push_back(ch);
    if (line->size() > 4096) {
      return false;
    }
  }
}

// Serves one connection: the handshake followed by any number of decisions.
void ServeConnection(int fd) {
  std::string line;
  if (!ReadLine(fd, &line) || JsonField(line, "type") != "hello") {
    SendAll(fd, "{\"ok\":false}\n");
    return;
  }
  const std::string digest = JsonField(line, "policyDigest");
  if (digest.empty()) {
    SendAll(fd, "{\"ok\":false}\n");
    return;
  }
  if (!SendAll(fd, "{\"ok\":true,\"policyDigest\":\"" + digest + "\"}\n")) {
    return;
  }
  while (ReadLine(fd, &line)) {
    if (JsonField(line, "type") != "request") {
      SendAll(fd, "{\"decision\":\"deny\"}\n");
      continue;
    }
    const std::string capability = JsonField(line, "capability");
    const std::string resource = JsonField(line, "resource");
    const char *decision = IsDenied(capability, resource) ? "deny" : "allow";
    std::fprintf(stderr, "{\"capability\":\"%s\",\"resource\":\"%s\",\"decision\":\"%s\"}\n", capability.c_str(),
                 resource.c_str(), decision);
    std::fflush(stderr);
    if (!SendAll(fd, std::string("{\"decision\":\"") + decision + "\"}\n")) {
      return;
    }
  }
}

void OnSignal(int) {
  unlink(gSocketPath.c_str());
  std::_Exit(0);
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: broker_reference <socket-path> [--max-connections N] [--deny CAP RESOURCE]...\n");
    return 2;
  }
  gSocketPath = argv[1];
  long maxConnections = -1;
  for (int i = 2; i < argc; ++i) {
    if (strcmp(argv[i], "--max-connections") == 0 && i + 1 < argc) {
      maxConnections = std::atol(argv[++i]);
    } else if (strcmp(argv[i], "--deny") == 0 && i + 2 < argc) {
      gDenyRules.push_back({argv[i + 1], argv[i + 2]});
      i += 2;
    } else {
      std::fprintf(stderr, "broker_reference: unknown argument %s\n", argv[i]);
      return 2;
    }
  }

  struct sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (gSocketPath.size() >= sizeof(addr.sun_path)) {
    std::fprintf(stderr, "broker_reference: socket path too long\n");
    return 2;
  }
  std::strncpy(addr.sun_path, gSocketPath.c_str(), sizeof(addr.sun_path) - 1);
  unlink(gSocketPath.c_str());
  const int listener = socket(AF_UNIX, SOCK_STREAM, 0);
  if (listener < 0 || bind(listener, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 ||
      listen(listener, 4) != 0) {
    std::fprintf(stderr, "broker_reference: cannot listen on %s\n", gSocketPath.c_str());
    return 1;
  }
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);
  std::fprintf(stderr, "broker_reference: listening on %s\n", gSocketPath.c_str());
  std::fflush(stderr);

  long served = 0;
  while (maxConnections < 0 || served < maxConnections) {
    const int fd = accept(listener, nullptr, nullptr);
    if (fd < 0) {
      continue;
    }
    ServeConnection(fd);
    close(fd);
    ++served;
  }
  close(listener);
  unlink(gSocketPath.c_str());
  return 0;
}
