#!al
# Edge cases: empty containers, rapid alloc/free, large objects (>256B slab limit)

function edge_empty() {
  # Empty containers — create and discard
  i = 0
  while i < 10000 {
    a = []
    b = {}
    c = set()
    d = ""
    e = void
    i = i + 1
  }
}

function edge_rapid() {
  # Rapid alloc/dealloc — stress the allocator's free path
  i = 0
  while i < 50000 {
    x = 42
    y = "hello"
    z = [i, i + 1, i + 2]
    i = i + 1
  }
}

function edge_large() {
  # Large objects > 256 bytes (exceeds slab allocator block size)
  # Must use malloc path in GcAllocator
  class BigContainer {
    data = void
    meta = void
    extra = void
  }

  function make_big_string() {
    s = ""
    j = 0
    while j < 100 {
      s = s + "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890"
      j = j + 1
    }
    return s
  }

  i = 0
  while i < 2000 {
    bc = BigContainer()
    bc.data = make_big_string()
    bc.meta = make_big_string()
    bc.extra = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    i = i + 1
  }
}

edge_empty()
edge_rapid()
edge_large()
<: "done\n"
