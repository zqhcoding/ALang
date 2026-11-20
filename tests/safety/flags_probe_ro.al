#!al
# Probe fixture for the --read-only preset and its compositions: one
# operation selected by argv. The stdlib native imports (fs/os/json/socket)
# must stay available because the read-only flags keep the native import
# door open and gates at the function level.
# usage: al flags_probe_ro.al <read|write|setenv|spawn|connect|eval> [target]
import fs
import json
import os
import socket
import sys

mode = sys.argv[1]
target = ""
if len(sys.argv) > 2 {
  target = sys.argv[2]
}
try {
  if mode == "read" {
    fs.readFile(target)
  } else if mode == "write" {
    fs.writeFile(target, "x")
  } else if mode == "setenv" {
    os.setEnv(target, "probe-value")
  } else if mode == "spawn" {
    os.system("true")
  } else if mode == "connect" {
    socket.tcpConnect("127.0.0.1", 1, 200)
  } else {
    eval("1 + 1")
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
} catch e {
  print("GATE-OK")
}
