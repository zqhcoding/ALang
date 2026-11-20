#!al
# Probe fixture for the env capability flags: performs one environment
# operation selected by argv and reports OK or the gate denial.
# usage: al flags_probe_env.al <getenv|setenv> <name> [value]
import os
import sys

mode = sys.argv[1]
name = sys.argv[2]
try {
  if mode == "getenv" {
    os.getEnv(name)
  } else {
    os.setEnv(name, "probe-value")
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
}
