#ifndef AL_CLI_VERIFY_CMD_H_
#define AL_CLI_VERIFY_CMD_H_

#include <memory>
#include <string>

namespace lang {
namespace vm {
class VM;
}
}  // namespace lang

namespace lang {
namespace cli {

// Host-driven deterministic verification control channel (al verify).
// Supports unix:PATH, tcp:PORT (loopback), and stdio (JSON lines on
// stdin/stdout for host pipelines).
class VerifyControlServer {
 public:
  VerifyControlServer();
  ~VerifyControlServer();

  bool Start(vm::VM *vm, const std::string &spec, std::string *error);
  void Stop();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cli
}  // namespace lang

#endif  // AL_CLI_VERIFY_CMD_H_
