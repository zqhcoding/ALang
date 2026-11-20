#!al
# Probe child for the recipes mirror: one operation selected by argv,
# reporting OK, DENIED <capability>, or GATE-OK (the gate allowed an
# operation that then failed environmentally, e.g. a refused connect).
# usage: al recipe_probe.al <read|write|setenv|spawn|connect|eval|exithandler> [target]
import fs
import json
import os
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
    os.setEnv(target, "v")
  } else if mode == "spawn" {
    os.system("true")
  } else if mode == "connect" {
    import socket
    socket.tcpConnect("127.0.0.1", 1, 200)
  } else if mode == "eval" {
    eval("1 + 1")
  } else {
    registerExitHandler(function() {
    })
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
} catch e {
  print("GATE-OK")
}
