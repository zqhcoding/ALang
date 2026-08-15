#!al
# Dict literal with string values: the Object wrapper is RC-freed each
# iteration (reassignment of d), orphaning its internal Dict container.
# SweepPhase collects the orphaned Dict, and DecRefChildStrings must
# decrement the refcount of each GcString child so it reaches 0 and is
# collected. Without that pass the strings stay alive forever behind the
# "GcType_String && refcount > 0" keep-alive rule and RSS grows unbounded.
# Runs at the default adaptive GC threshold (sweep fires naturally).

i = 0
while i < 100000 {
  d = {"label": "item_" + str(i % 100), "tag": "v" + str(i % 50), "idx": str(i)}
  _ = d["label"]
  i = i + 1
}
<: "done\n"
