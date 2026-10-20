#!al
# Burst-alloc cap guard: three back-to-back wrap-map-style rebuild passes
# over a mid-size fixture under a ratchet-pinning growth factor
# (AL_GC_GROWTH=100 pinned in the .env). The adaptive GC threshold
# (liveCount x growthFactor, allocation-count trigger) is capped so a
# sustained allocation burst cannot ratchet the heap to multi-GB and stall
# the VM thread in the round's sweep past the watchdog. Counts are exact
# per pass: a resume that replays finished instructions duplicates rows
# (too many), lost iterations shrink them. Full-scale red-green for the
# cap (3x 1.5M-row rebuilds: pre-fix watchdog abort, post-fix completes)
# was validated out-of-suite and is distilled in the issue filing.

N = 20000
lines = []
i = 0
while i < N {
    # 12 fields of length 4: one native split call per line, one map append
    # per field - the preview soft-wrap rebuild's allocation shape.
    lines.append("aaaa,bbbb,cccc,dddd,eeee,ffff,gggg,hhhh,iiii,jjjj,kkkk,llll")
    i += 1
}

totalRows = 12 * N
pno = 0
while pno < 3 {
    rows = 0
    checksum = 0
    li = 0
    while li < N {
        for st : lines[li].split(",") {
            m = {"line": li, "start": st.len}
            rows += 1
            checksum += m["start"]
        }
        li += 1
    }
    assert(rows == totalRows, "pass " + str(pno) + " row count: " + str(rows))
    assert(checksum == 48 * N, "pass " + str(pno) + " checksum: " + str(checksum))
    pno += 1
}
print(%"PASS burst threshold cap: passes=3 rows={totalRows}\n")
