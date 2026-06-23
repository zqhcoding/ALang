#!al
# Bug reproduction: module deduplication fails for class instances
# when the same physical .al file is imported with "as" alias.
#
# A-Lang spec (12.1.7): "Module deduplication: same physical .al file
# imported under different path names creates ONE shared module instance
# (file-path canonicalization)."
#
# Bug: import X as a1 and import X as a2 create SEPARATE module instances.
# Each instance runs _inst = Counter() independently, creating separate
# class objects. State mutations via a1 are NOT visible through a2.
#
# This breaks the OOP refactoring pattern where module-level class instances
# (_pm = PlanMode(), _cfgMgr = ConfigManager(), etc.) replace module-level
# variables. With extern, cross-module writes worked without dedup.
# With class instances, dedup MUST work for shared state.

import modules/dedup/counter as alias1
import modules/dedup/counter as alias2

# Set count via alias1
alias1.IncCount()
alias1.IncCount()
<: %"alias1.GetCount() = {alias1.GetCount()}  (expected: 2)\n"

# Read count via alias2 — should see 2 if dedup works
countViaAlias2 = alias2.GetCount()
<: %"alias2.GetCount() = {countViaAlias2}  (expected: 2 if dedup works, 0 if broken)\n"

# Diagnosis
if countViaAlias2 == 2 {
    <: "PASS: module dedup works — same instance shared across aliases\n"
} else {
    <: "FAIL: module dedup broken — each alias creates separate instance\n"
    <: "BUG: import X as alias1 and import X as alias2 should share\n"
    <: "      the same module instance (per spec 12.1.7), but they don't.\n"
    assert(false, 'module dedup broken via aliases')
}
