#!al
# Regression guard: native-module dlopen must not install the ASAN runtime
# late (SIGABRT "Interceptors are not working").
#
# Observed on the 2026-11-07 22:14 macOS ASAN build (binary replaced before
# bisection; fixed in the same day's 22:44 build):
#   - a script importing ONLY `time` ran fine;
#   - a script importing os + time + logging and calling into logging
#     aborted at process start of the logging call path with:
#       ==<pid>==ERROR: Interceptors are not working. This may be because
#       AddressSanitizer is loaded too late (e.g. via dlopen).
#       [CRASH] why: SIGABRT
#     exit code 134, zero script output.
#   - the same abort hit a vscode-style host (imports os/fs/json/time/
#     logging/http) on its first logging call.
#
# Expected: importing and calling the logging module never aborts, under
# ASAN or otherwise -- interceptors must be installed at process start
# (link/preload the runtime), not lazily via a later dlopen. This test
# exercises the full minimal path that used to abort: import the native
# pair, configure a file handler, emit records through module functions
# and a logger object, then verify the file contents.

import time
import fs
import logging
import path
import sys

LOG = path.dirName(fs.realpath(sys.argv[0])) + "/asan_interceptor_" + str(time.timeNs()) + ".log"

logging.basicConfig(logging.DEBUG, "%(levelname)s %(message)s", void, LOG, "a")

logging.debug("repro debug line")
logging.info("repro info line")
logging.warning("repro warning line")

logger = logging.getLogger("repro.child")
logger.info("repro child line")

content = fs.readFile(LOG)
assert(content.contains("repro debug line"))
assert(content.contains("repro info line"))
assert(content.contains("repro warning line"))
assert(content.contains("repro child line"))
assert(content.contains("DEBUG") && content.contains("WARNING"))

# A second logging call after file I/O and string work: the old abort also
# fired when the first intercepted native call landed after other module
# loads had run.
time.sleep(0.01)
logging.error("repro error line")
assert(fs.readFile(LOG).contains("repro error line"))

logging.shutdown()
fs.removeFile(LOG)
<: "asan late-interceptor repro: logging path OK"
