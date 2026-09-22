# Test: set.remove backward-shift correctness under heavy probe clustering
#
# Companion to test_set_remove_object_corruption.al. That test covers the
# minimal 2/3-object cluster; this one stresses the erase backfill with many
# object members so collided probe chains shift repeatedly, including:
#   - removing elements in the middle of a probe chain
#   - removing an element whose next neighbor sits at its home slot
#   - re-adding a removed element into the shifted region
#
# Object slots hash by pointer word, so a large batch of freshly allocated
# instances produces real collisions regardless of allocator layout. Every
# step validates with assert().

class Node {
    id = 0
}

# ===== build 200 members, verify all findable =====
nodes = []
i = 0
while i < 200 {
    n = Node()
    n.id = i
    nodes.append(n)
    i += 1
}

s = set()
for n : nodes {
    s.add(n)
}
assert(s.len == 200)
for n : nodes {
    assert(s.contains(n) == true)
}

# ===== remove even-index members (mid-cluster removals) =====
i = 0
while i < 200 {
    if i % 2 == 0 {
        s.remove(nodes[i])
    }
    i += 1
}
assert(s.len == 100)

i = 0
while i < 200 {
    if i % 2 == 0 {
        assert(s.contains(nodes[i]) == false)
    } else {
        assert(s.contains(nodes[i]) == true)
    }
    i += 1
}

# ===== drain-style: repeatedly remove the first survivor =====
s2 = set()
for n : nodes {
    s2.add(n)
}
i = 0
while i < 200 {
    s2.remove(nodes[i])
    assert(s2.len == 200 - i - 1)
    i += 1
}
assert(s2.len == 0)

# ===== re-add removed members into the shifted region =====
s3 = set()
for n : nodes {
    s3.add(n)
}
i = 0
while i < 50 {
    s3.remove(nodes[i])
    i += 1
}
assert(s3.len == 150)
i = 0
while i < 50 {
    s3.add(nodes[i])
    i += 1
}
assert(s3.len == 200)
for n : nodes {
    assert(s3.contains(n) == true)
}

# ===== value-type members under the same clustering pressure =====
sv = set()
i = 0
while i < 500 {
    sv.add(i * 32)
    i += 1
}
assert(sv.len == 500)
i = 0
while i < 500 {
    if i % 3 == 0 {
        sv.remove(i * 32)
    }
    i += 1
}
assert(sv.len == 333)
i = 0
while i < 500 {
    if i % 3 == 0 {
        assert(sv.contains(i * 32) == false)
    } else {
        assert(sv.contains(i * 32) == true)
    }
    i += 1
}

<: "all assertions passed\n"
