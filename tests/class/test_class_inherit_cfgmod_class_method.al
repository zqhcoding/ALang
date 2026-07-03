#!al
# Test: cross-module extern cfg_mod bug
# When a class method uses 'extern cfg_mod' and is called from a different module,
# Inst_LoadGlobal must resolve against the DEFINING module's symbol pool.
import tests/inherit_test/strategy_mgr_for_test

result = strategy_mgr_for_test.ExecuteChat(void, void, 0.0)
assert(result == "multi_model_config_result", "FAILED: got '" + str(result) + "'")
<: "PASS: cross-module method call resolves correct module-level import\n"
