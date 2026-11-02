# This test validates that a module can be imported from a subdirectory path,
# demonstrating that the search path resolves correctly relative to the entry script.
import sub/helper_alias

assert(helper_alias.Greet() == "hello from sub")
assert(helper_alias.Value() == 99)
