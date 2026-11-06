// test_gc_root_anchor_census.al - root-anchor census guard for the
// trial-deletion cycle collector.
//
// The rc arithmetic (rc - internalIn > 0) kills a visited node when its
// external margin zeroes out. When that happens to a ROOT-HELD object, the
// island reclaims it while a C++ root structure still names it - the
// module-namespace UAF family (748-object island wave). The census names
// every visited node a C++ root structure directly holds and overrides the
// math; propagation revives the named node's subtree.
//
// The fault-injection knob (AL_GC_FAULTINJ_PHANTOM_EDGES, set in the .env)
// inflates internalIn by one for every root-named visited node - the
// measured defect shape where a phantom internal edge exactly cancels the
// external anchor unit. With the census override disabled (the AL_GC_STATS
// token "nocensus" - the pre-census collector) this
// test MUST fail: keeper is math-dead, islanded and freed while the main
// frame still holds it (use-after-free under ASan). With the census active
// keeper must survive every round, its subtree must be revived by
// propagation, and the genuinely dead cycle (junk, whose member holds a real
// unit on keeper) must still be reclaimed without dropping keeper.
//
// keeper is a FUNCTION LOCAL on purpose: locals live in the executing C++
// frame's vars (directly root-named by the census walk). Script-level
// globals live in the module namespace's attrs - the namespace is a
// structural anchor whose real units surface as rc external margin, so a
// global cannot go math-dead and would make this guard vacuous.

func churn(n) {
    i = 0
    while i < n {
        a = {}
        b = []
        a.peer = b
        b.append(a)
        a = 0
        b = 0
        i = i + 1
    }
    return 1
}

func main() {
    // Genuinely dead garbage: a self-cycle whose member holds a REAL unit on
    // keeper. The island reclamation releases that unit through the island
    // member's child slots - the census-saved survivor must be pinned during
    // the passes and survive the release.
    junk = {}
    junk.self = junk
    junk.pin = []

    keeper = {"v": 41}
    keeper.child = {"w": 2}
    junk.pin.append(keeper)

    // Purple keeper via an eagerly-dying transient holder: the list's last
    // unit drops to zero (eager RC free), its element slot releases keeper's
    // unit, and the surviving decrement (frame local + junk.pin element
    // remain) buffers keeper as a cycle candidate. A dead temporary variable
    // alone is not enough - the bytecode pass may drop the dead store.
    holder = [keeper]
    holder = 0
    junk = 0

    // Drive rounds: round requests coalesce to one per ~100ms window
    // (kMinGcIntervalMs), so the churn must span several windows. The round
    // after keeper's purple visits keeper together with the junk graph.
    // Churn also keeps cycle reclamation honest in both modes.
    i = 0
    while i < 200 {
        r = churn(2000)
        assert(r == 1)
        i = i + 1
    }

    // Root-named survivor: the census must have overridden the (faulted)
    // math.
    assert(keeper.v == 41)
    assert(keeper.child.w == 2)
    keeper.v = 42
    assert(keeper.v == 42)
    assert(keeper.child.w == 2)

    print("census-guard-ok")
}

main()
