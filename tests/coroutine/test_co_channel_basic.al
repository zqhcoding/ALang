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
assert(got[0] == 0 && got[1] == 1 && got[2] == 2 && got[3] == 3 && got[4] == 4, "FIFO values: " + str(got))
assert(ch.len == 0, "buffer drained")
p.wait(5000)
assert(ch.closed == true, "producer closed it")
try {
    ch.recv()
    assert(false, "recv on closed+empty must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "closed class: " + type(e).name)
}
<: "PASS channel basic"
