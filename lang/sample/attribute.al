#!al

# attribute.al - attribute access and call chaining.

class Node {
  value = 0
  next = void

  # Methods returning this enable call chaining.
  function Append(v) {
    if this.next == void {
      this.next = Node(value=v)
    } else {
      this.next.Append(v)
    }
    return this
  }

  function ToStr() {
    head = this
    out = ""
    while head != void {
      out += %" {head.value} ->"
      head = head.next
    }
    return out + " void"
  }
}

chain = Node(value=1).Append(2).Append(3)
<: chain.value           # 1
<: chain.next.value      # 2
<: "\n"
<: chain.ToStr() + "\n"

# Nested attribute writes on containers held in attributes.
counter = {"hits": 0}
hits = counter["hits"]
counter["hits"] = hits + 1
<: %"hits = {counter['hits']}\n"
