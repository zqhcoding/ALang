#!al
# Dispatch fixture for the gate matrices: exactly ONE side-effecting
# operation selected by argv, so a gated parent run can observe the
# capability decision for every interface with a fixed fixture layout (the
# parent creates /tmp/alang_gate_fx ungated; this child only touches it).
# Output: OK (allowed and executed), DENIED <capability> (gate refusal), or
# SYS-ERR <type> (gate allowed, the system layer refused - which still
# proves the grant for gate-matrix purposes).
import fs
import http
import os
import pty
import socket
import sys

op = sys.argv[1]
FX = sys.argv.len >= 4 ? sys.argv[2] : "/tmp/alang_gate_fx"
OTHER = sys.argv.len >= 4 ? sys.argv[3] : "/tmp/alang_gate_fx_other"

try {
  if op == "fs.writeFile" {
    fs.writeFile(FX + "/w.txt", "x")
  } else if op == "fs.writeBytes" {
    fs.writeBytes(FX + "/w.bin", b"x")
  } else if op == "fs.appendFile" {
    fs.appendFile(FX + "/app.txt", "x")
  } else if op == "fs.removeFile" {
    fs.removeFile(FX + "/rm.txt")
  } else if op == "fs.removeTree" {
    fs.removeTree(FX + "/tree")
  } else if op == "fs.rename" {
    fs.rename(FX + "/ren_a.txt", FX + "/ren_b.txt")
  } else if op == "fs.copyFile" {
    fs.copyFile(FX + "/cp_src.txt", FX + "/cp_dst.txt")
  } else if op == "fs.copyTree" {
    fs.copyTree(FX + "/ctree", FX + "/ctree_copy")
  } else if op == "fs.renameCross" {
    fs.rename(OTHER + "/ren_src.txt", FX + "/ren_cross.txt")
  } else if op == "fs.copyFileCross" {
    fs.copyFile(OTHER + "/cp_src.txt", FX + "/cp_dst.txt")
  } else if op == "fs.copyTreeCross" {
    fs.copyTree(OTHER + "/ctree", FX + "/ctree_cross")
  } else if op == "fs.mkDir" {
    fs.mkDir(FX + "/newdir")
  } else if op == "fs.removeDir" {
    fs.removeDir(FX + "/olddir")
  } else if op == "fs.chmod" {
    fs.chmod(FX + "/ch.txt", 0o600)
  } else if op == "fs.touch" {
    fs.touch(FX + "/t.txt")
  } else if op == "fs.openWrite" {
    f = fs.open(FX + "/oh.txt", "w")
    f.write("x")
    f.close()
  } else if op == "os.setEnv" {
    os.setEnv("ALANG_GATE_FX_VAR", "v")
  } else if op == "os.unsetEnv" {
    os.unsetEnv("ALANG_GATE_FX_VAR")
  } else if op == "os.getEnv" {
    os.getEnv("ALANG_GATE_FX_VAR")
  } else if op == "os.chDir" {
    os.chDir(FX)
  } else if op == "os.chmod" {
    os.chmod(FX + "/ch.txt", 0o600)
  } else if op == "os.system" {
    os.system("true")
  } else if op == "os.popen" {
    os.popen("true")
  } else if op == "os.popenBytes" {
    os.popenBytes("true")
  } else if op == "os.spawn" {
    p = os.spawn(["true"])
    p.wait()
  } else if op == "os.kill" {
    os.kill(os.pid(), 0)
  } else if op == "os.killSelf" {
    os.kill(os.pid(), 15)
  } else if op == "socket.tcpConnect" {
    socket.tcpConnect("127.0.0.1", 1, 200)
  } else if op == "socket.dnsResolve" {
    socket.dnsResolve("127.0.0.1")
  } else if op == "socket.unixConnect" {
    socket.unixConnect(FX + "/ctl.sock")
  } else if op == "socket.unixConnectOther" {
    socket.unixConnect(FX + "/other.sock")
  } else if op == "socket.udpSendTo" {
    u = socket.udpBind("127.0.0.1", 0)
    socket.udpSendTo(u, "x", "127.0.0.1", 1)
    socket.udpClose(u)
  } else if op == "socket.tcpListen" {
    l = socket.tcpListen("127.0.0.1", 0)
    socket.udpClose(l)
  } else if op == "socket.udpBind" {
    u = socket.udpBind("127.0.0.1", 0)
    socket.udpClose(u)
  } else if op == "http.get" {
    http.get("http://127.0.0.1:1/")
  } else if op == "http.server" {
    s = http.server("127.0.0.1", 0, function(req) {
      return {"status": 200, "body": ""}
    })
    s.stop()
  } else if op == "http.staticFile" {
    http.staticFile({"path": "/w.txt"}, FX)
  } else if op == "fs.watch" {
    id = fs.watch(FX)
    fs.unwatch(id)
  } else if op == "fs.watchList" {
    id = fs.watch([FX, FX])
    fs.unwatch(id)
  } else {
    print("UNKNOWN-OP")
    sys.exit(2)
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability + " " + e.resource)
} catch e {
  print("SYS-ERR " + type(e).name)
}
