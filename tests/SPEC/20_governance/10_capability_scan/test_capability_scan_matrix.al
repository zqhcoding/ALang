#!al
# The static pre-scan maps every side-effecting interface onto the gate
# vocabulary (the manifest must stay a superset of what the gate enforces):
# the os process family and pty.spawn are run.spawn, env mutators are
# env.write, os.chDir/os.chmod are fs.write, listening shapes are
# net.listen, outbound shapes are net.connect, signal/eval/gc map to their
# own capabilities, and bare eval/exec are eval.
import os
import fs
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

function ScanOf(body) {
  script = dir + "/scan_matrix_child.al"
  fs.writeFile(script, body)
  r = os.popen(%"{bin} --capability-scan {script}")
  fs.removeFile(script)
  return r
}

function AssertHas(r, cap, what) {
  assert(r.find("\"" + cap + "\"") >= 0, what + " must report " + cap + ", got: " + r)
}

r = ScanOf("import os\nos.system(\"true\")\nos.popen(\"true\")\nos.spawn([\"true\"])\nos.kill(1, 0)\n")
AssertHas(r, "run.spawn", "the os process family")

r = ScanOf("import os\nos.setEnv(\"A\", \"b\")\nos.unsetEnv(\"A\")\n")
AssertHas(r, "env.write", "the env mutators")

r = ScanOf("import os\nos.getEnv(\"A\")\n")
AssertHas(r, "env.read", "getEnv")

r = ScanOf("import os\nos.chDir(\"/tmp\")\nos.chmod(\"/tmp/x\", 0o600)\n")
AssertHas(r, "fs.write", "os.chDir/os.chmod")

r = ScanOf("import socket\nsocket.tcpListen(\"127.0.0.1\", 1)\nsocket.udpBind(\"127.0.0.1\", 1)\n")
AssertHas(r, "net.listen", "the listening shapes")

r = ScanOf("import socket\nsocket.tcpConnect(\"127.0.0.1\", 1)\nsocket.dnsResolve(\"docs.example.com\")\nsocket.udpSendTo(void, \"x\", \"127.0.0.1\", 1)\n")
AssertHas(r, "net.connect", "the outbound socket shapes")

r = ScanOf("import http\nhttp.get(\"http://docs.example.com/\")\n")
AssertHas(r, "net.connect", "http.get")

r = ScanOf("import http\nhttp.server(\"127.0.0.1\", 1, void)\n")
AssertHas(r, "net.listen", "http.server")

r = ScanOf("import pty\npty.spawn([\"/bin/echo\"])\n")
AssertHas(r, "run.spawn", "pty.spawn")

r = ScanOf("import signal\nsignal.enableSignals([\"SIGHUP\"])\nsignal.waitSignal(\"SIGHUP\")\n")
AssertHas(r, "signal", "the signal family")

r = ScanOf("import debug\ndebug.printExpr(\"1\")\n")
AssertHas(r, "eval", "debug.printExpr")

r = ScanOf("import gc\ngc.collect(\"cycle\")\n")
AssertHas(r, "gc.collect", "gc.collect")

r = ScanOf("eval(\"1\")\nexec(\"1\")\n")
AssertHas(r, "eval", "bare eval/exec")

<: "PASS: capability scan full-surface matrix"
