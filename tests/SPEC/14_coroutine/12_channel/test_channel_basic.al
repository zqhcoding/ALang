# SPEC 14.12 channel: FIFO buffered channel, rendezvous handoff, close
# semantics, len/closed views.
function Producer(ch, n) {
  for i : range(n) {
    ch.send(i)
  }
  ch.close()
  return n
}

ch = channel(2)
p = co Producer(ch, 5)
got = []
for x : range(5) {
  v = ch.recv()
  got.append(v)
}
assert(got.len == 5, "count: " + str(got.len))
assert(got[0] == 0 && got[1] == 1 && got[2] == 2 && got[3] == 3 && got[4] == 4, "FIFO: " + str(got))
assert(ch.len == 0, "buffer drained")
p.wait(5000)
assert(ch.closed, "producer closed the channel")
try {
  ch.recv()
  assert(false, "recv on closed+drained must throw")
} catch e {
  assert(type(e).name == "ChannelClosedError", "closed class: " + type(e).name)
}

# tryRecv on empty non-closed channel: [void, false]
ch2 = channel(1)
r = ch2.tryRecv()
assert(r[1] == false, "tryRecv on empty: ok=false")
ch2.send(7)
r2 = ch2.tryRecv()
assert(r2[1] == true && r2[0] == 7, "tryRecv value: " + str(r2))
ch2.close()
r3 = ch2.tryRecv()
assert(r3[1] == false, "tryRecv on closed+empty: ok=false")

<: "spec-basic-done"
