#!al
import logging

# Defaults cover every trailing parameter; the root level is the only
# required positional argument.
logging.basicConfig(logging.ERROR)
root = logging.getLogger("")
assert(root.level == logging.ERROR)

root2 = logging.getLogger("")
assert(root2.level == logging.ERROR)

handlerCount = root.handlers().len
logging.basicConfig(logging.DEBUG)
assert(root.level == logging.DEBUG)
assert(root.handlers().len == handlerCount)

# New positional order: level, fmt, style, filename, filemode, stream.
logging.basicConfig(logging.INFO, "%(levelname)s %(message)s", void, void, void, "stdout")
assert(root.level == logging.INFO)
assert(root.handlers().len == 1)

# Keyword form (module functions support named arguments).
logging.basicConfig(level=logging.WARNING, fmt="%(message)s", stream="stderr")
assert(root.level == logging.WARNING)
assert(root.handlers().len == 1)

# filename and stream are mutually exclusive.
caught = false
try {
  logging.basicConfig(logging.INFO, void, void, "/tmp/alang_basic_config_mutex.log", "a", "stdout")
} catch e : ValueError {
  caught = true
}
assert(caught, "filename + stream must raise ValueError")

# Explicit void keeps the default console target (stderr).
logging.basicConfig(logging.INFO, void, void, void, void, void)
assert(root.handlers().len == 1)

<: "PASS: basicConfig tests\n"
