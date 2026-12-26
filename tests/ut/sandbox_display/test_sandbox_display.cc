// Sandbox display guard (macOS): under --sandbox-os the WindowServer mach
// lookups follow the policy's display grant. The driver builds two sandbox
// policies (display granted / withheld), runs a probe mode of this binary
// inside the sandbox through `al --sandbox-os`, and asserts the active
// display count reflects the grant: withheld denies the WindowServer
// connection (count 0), granted restores it. A host without a GUI session
// skips: an ungated probe with zero active displays proves nothing about the
// sandbox.
//
// Probe mode: argv[1] == "--probe-display" prints DISPLAY-COUNT=<n> and
// exits 0. The sandboxed interpreter starts the probe via os.spawnProcess,
// so the grandchild inherits the Seatbelt sandbox.
//
// macOS only: AppKit/CoreGraphics and the Seatbelt backend. tests/run.sh and
// tests/run.ps1 skip this directory off that platform.

#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/dyld.h>

#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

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

int ProbeDisplayCount(void) {
  CGDirectDisplayID ids[16];
  uint32_t count = 0;
  CGGetActiveDisplayList(16, ids, &count);
  return static_cast<int>(count);
}

std::string SlurpCommand(const std::string &cmd) {
  FILE *pipe = ::popen(cmd.c_str(), "r");
  if (pipe == nullptr) {
    return std::string();
  }
  std::string out;
  char buf[512];
  size_t n = 0;
  while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0) {
    out.append(buf, n);
  }
  ::pclose(pipe);
  return out;
}

int CountFromOutput(const std::string &out) {
  const std::string marker = "DISPLAY-COUNT=";
  const size_t pos = out.find(marker);
  if (pos == std::string::npos) {
    return -1;
  }
  return std::atoi(out.c_str() + pos + marker.size());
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
    std::printf("DISPLAY-COUNT=%d\n", ProbeDisplayCount());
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
  const std::string code = "import os\nimport time\np = os.spawn([\"" + self +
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
                           "print(out)";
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

  if (withheld != 0) {
    std::printf("FAIL sandbox_display: the display-withheld sandbox must deny the WindowServer (count %d)\n", withheld);
    return 1;
  }
  if (granted < 1) {
    std::printf("FAIL sandbox_display: the display-granted sandbox must keep the WindowServer (count %d)\n", granted);
    return 1;
  }

  std::printf("PASS sandbox_display: withheld=%d granted=%d\n", withheld, granted);
  return 0;
}
