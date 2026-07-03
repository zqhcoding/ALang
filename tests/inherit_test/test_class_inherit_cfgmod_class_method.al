#!al
# Test: Cross-module method call — when a method accesses a module-level import
# via 'extern', the InstLoadGlobal instruction must resolve against the DEFINING
# module's symbol pool, not the CALLER's module.
#
# Bug scenario (reproduced from agent/strategies/reviewer.al):
# - reviewer_for_test.al imports config_for_test as cfg_mod
# - Reviewer.ExecuteChat uses 'extern cfg_mod' + cfg_mod.GetMultiModelConfig()
# - strategy_mgr_for_test.al stores a Reviewer() instance and calls ExecuteChat
# - strategy_mgr_for_test.al also imports config_for_test (with the SAME alias)
#   which creates cfg_mod at a different global index in its own module
# - Without the fix, InstCallMethod inherits moduleObject from strategy_mgr's frame,
#   so InstLoadGlobal resolves cfg_mod at strategy_mgr's index (wrong value)

import tests/inherit_test/strategy_mgr_for_test

result = strategy_mgr_for_test.ExecuteChat(void, void, 0.0)
assert(result == "multi_model_config_result", "FAILED: got '" + str(result) + "'")
<: "PASS: cross-module method call resolves correct module-level import\n"
