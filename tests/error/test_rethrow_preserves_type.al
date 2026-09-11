#!al
# A bare rethrow must preserve the exception type and message: the uncaught
# report keeps FileNotFoundError and the original message instead of an
# empty unnamed RuntimeError.
import fs
try {
    fs.readFile("/nonexistent_rethrow_guard")
} catch e {
    throw
}
