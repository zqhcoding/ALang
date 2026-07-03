#!al
import cross_caller

result = cross_caller.Execute(void, void, 0.0)
assert(result == "multi_model_config_result", "FAILED: got '" + str(result) + "'")
<: "PASS: cross-module method call resolves correct module-level import\n"
