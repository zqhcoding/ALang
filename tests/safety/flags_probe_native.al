#!al
# Probe fixture for the native-module gate: json loads through dlopen, so
# this import succeeds only when the run's native flags allow it.
try {
  import json
  print("OK " + str(type(json)))
} catch e : CapabilityError {
  print("DENIED " + e.capability)
}
