#!al
# GC: interned dict keys + unique string/object values escape — leak detection.
# Dict literals with constant interned keys ("label"/"tag") and per-iteration
# unique string values. SweepPhase keeps strings with refcount>0 alive, then
# DecRefChildStrings re-collects them. If a string value is ever orphaned by
# a prematurely-freed container, it leaks behind the keep-alive rule.
# Distinct from mem_dict_str_leak: also escapes objects with many attrs and
# nested lists (full GC object paths, not just the Object wrapper + Dict).

class Row {
  id = 0
  name = ""
  tags = void
}

i = 0
while i < 60000 {
  d = {
    "label": "item_" + str(i % 1000),
    "tag": "v" + str(i % 500),
    "idx": str(i)
  }
  # escape the values: a look into the dict must not disturb ownership
  _ = d["label"]
  r = Row()
  r.id = i
  r.name = "row_" + str(i)
  r.tags = [str(i), str(i + 1), {"n": i}]
  # d and r both dropped — interned keys stay (immortal), unique values + Row
  # must be reclaimed. Leak of either grows RSS linearly with i.
  i = i + 1
}
<: "done\n"