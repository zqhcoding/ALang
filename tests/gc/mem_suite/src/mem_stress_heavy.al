#!al
# Stress: massive allocation across all types
# Combines RC-release and GC-cycle patterns in one heavy workload

class Node {
  val = 0
  next = void
  prev = void
}

function build_chain(n) {
  head = Node()
  head.val = 0
  prev = head
  j = 1
  while j < n {
    cur = Node()
    cur.val = j
    prev.next = cur
    cur.prev = prev
    prev = cur
    j = j + 1
  }
  return head  # Return head so caller can traverse
}

function make_dataset(size) {
  data = []
  j = 0
  while j < size {
    data = data + [{"id": j, "value": j * 2, "label": "item_" + str(j)}]
    j = j + 1
  }
  return data
}

i = 0
while i < 100 {
  # Mix 1: chain of objects (RC-released when chain goes out of scope)
  head = build_chain(200)

  # Mix 2: datasets
  ds = make_dataset(100)

  # Mix 3: dicts with nested lists
  d = {"chain": head, "data": ds, "meta": {"iter": i, "type": "stress"}}

  # Mix 4: create cycles and drop them
  a = Node()
  b = Node()
  a.next = b
  b.prev = a

  # All go out of scope — RC frees most, GC handles cycles
  i = i + 1
}
<: "done\n"
