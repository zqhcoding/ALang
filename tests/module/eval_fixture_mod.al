# Fixture for the eval import/read-write guards in test_eval_import_and_scope.al
evfix_z = 100
evfix_q = 5
function evfix_setw() {
  eval("evfix_q = 9")
  return evfix_q
}
