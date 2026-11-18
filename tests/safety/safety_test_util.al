#!al
# Shared helpers for the safety category: locate the interpreter binary and
# this directory without embedding absolute paths (repro commands stay
# neutral; machine-specific values come from the runtime itself).

import sys
import path

function SysExec() {
  return sys.executable
}

function EntryDir() {
  return path.dirName(sys.argv[0])
}
