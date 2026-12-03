# Watchdog guard child (spawned by test_watchdog_native_park_survives.al
# with AL_VM_WATCHDOG_TIMEOUT=2): the only coroutine parks inside the
# native http serve loop with nothing armed on the VM event loop - the
# exact shape the quiescent-pump check must hold on. The port arrives as
# the first extra CLI argument (pid-derived by the parent).
import http
import sys

port = int(sys.argv[1])

http.server("127.0.0.1", port, function(req) {
    return "watchdog-native-park-ok"
}).serve()
