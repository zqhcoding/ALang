#!al
# Guard: a module-level for-in whose element name collides with an imported
# module namespace must shadow only inside the loop and restore the module
# namespace after it (SPEC 5.2.2).
#
# The element used to reuse the import's own symbol slot with no restore, so
# post-loop references saw the last element value (int) instead of the
# namespace: path.toSlash("a/b") died with "expected object or string slot".
import path
import json

xs = [7, 8, 9]

# In-loop references resolve to the element.
seen = []
for path : xs {
    seen = seen + [path]
}
assert(seen.len == 3 && seen[0] == 7 && seen[2] == 9, "in-loop element shadowing works, got " + str(seen))

# Post-loop the module namespace is restored.
assert(type(path).name == "object", %"post-loop 'path' must be the module namespace, got {type(path).name}")
assert(path.toSlash("a/b") == "a/b", "restored namespace dispatches methods")

# The range-specialized loop path reuses the import slot as the counter and
# needs the same restore.
for path : range(3) { }
assert(path.toSlash("c/d") == "c/d", "range-loop shadow also restores the namespace")

# A second import shadowed by its element name restores too.
for json : xs { }
expectJson = "{" + "\"k\"" + ":1}"
assert(json.dumps({"k": 1}) == expectJson, "second shadowed import restores as well")

<: "test_forin_module_shadow_restore: PASS"
