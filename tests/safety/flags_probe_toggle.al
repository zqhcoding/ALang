#!al
# Probe fixture for the toggle capability flags: one gated operation
# selected by argv. Environmental failures after the gate allowed the
# operation (e.g. raw mode without a tty) report GATE-OK: the gate itself
# let the call through.
# usage: al flags_probe_toggle.al <spawn|eval|gc|exithandler|terminal|signal>
import os
import sys

import gc
import signal

mode = sys.argv[1]
try {
  if mode == "spawn" {
    os.system("true")
  } else if mode == "eval" {
    eval("1 + 1")
  } else if mode == "gc" {
    gc.collect("cycle")
  } else if mode == "exithandler" {
    registerExitHandler(function() {
    })
  } else if mode == "terminal" {
    setRawMode(true)
  } else {
    signal.enableSignals()
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
} catch e {
  print("GATE-OK")
}
