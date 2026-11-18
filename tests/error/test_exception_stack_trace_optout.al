#!al
# AL_STACKTRACE=0 opts out of the uncaught-exception call chain: the report
# falls back to the throw-point header alone (setEnv works because the
# trace is rendered in-process after the fault is recorded).
import os

os.setEnv("AL_STACKTRACE", "0")

function Outer() {
  return Inner()
}

function Inner() {
  return 1 / 0
}

Outer()
