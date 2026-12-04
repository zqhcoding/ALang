# A method rejects the void default accepted for module-level functions.
# Command: AL_MEM_DEBUG=0 timeout 120 "$AL_BIN" tests/class/test_class_method_void_default.al
# Observed: method parameter default must be a literal; exit status 1.
# Expected: omitted and explicit void arguments succeed; exit status 0.

class Metrics {
    provider = void

    function Init(provider = void) {
        this.provider = provider
        return this
    }
}

assert(Metrics().Init().provider == void, "omitted default must be void")
assert(Metrics().Init(void).provider == void, "explicit void must be accepted")
assert(Metrics().Init(7).provider == 7, "explicit values must override defaults")
print("method void default: PASS")
