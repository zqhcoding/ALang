#!al
# Module-namespace cycle-anchor guard (trial-deletion collector).
#
# A namespace imported with initializer pairs (pairCount>0) has NO
# moduleCache_ anchor: every real reference sits inside GC nodes (frames,
# other namespaces' attrs), so one wrongful island verdict reclaimed the
# whole import graph - live coroutines then UAF'd the freed namespace at
# the next module-symbol load (InstLoadGlobal / InstLoadAttr faces), and
# allocation history decided whether the corruption surfaced as an abort
# or as plain attribute loss. The kModuleNsFlag anchor makes namespaces
# structural roots: never candidate-buffered, never visited into the
# scanned subgraph, never islanded. This guard pins the contract under
# sustained cycle pressure: self-referencing containers drive repeated
# trial-deletion rounds while live frames keep loading module symbols.

import ns_anchor_mod(MOD_PARAM="guard")

gProbe = 0

assert(ns_anchor_mod.MOD_PARAM == "guard", "initializer override must reach the module namespace")
assert(ns_anchor_mod.AnchorValue() == "anchor-guard", "module symbol must load from the live namespace")

# Churn worker: runs in a spawned coroutine (root frame carries the spawning
# module's namespace) and loads BOTH the imported namespace's symbols and the
# entry-module globals - the two anchor shapes.
function AnchorChurn(n) {
    i = 0
    while i < 300 {
        a = []
        a.append(a)
        d = {}
        d["self"] = d
        i = i + 1
    }
    return ns_anchor_mod.AnchorValue() + "-" + str(gProbe) + "-" + str(n)
}

i = 0
while i < 200 {
    a = []
    a.append(a)
    d = {}
    d["self"] = d
    r = co AnchorChurn(i)
    got = r.result
    assert(got == "anchor-guard-" + str(i) + "-" + str(i), "module symbol must load from the live namespace inside coroutines, got: " + str(got))
    gProbe = gProbe + 1
    assert(ns_anchor_mod.MOD_PARAM == "guard", "namespace attrs must stay intact across churn rounds")
    i = i + 1
}

assert(gProbe == 200, "entry global must survive the churn")
assert(ns_anchor_mod.AnchorValue() == "anchor-guard", "final symbol load must resolve the live namespace")
<: "module namespace cycle-anchor guard passed"
