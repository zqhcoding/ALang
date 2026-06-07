function WaitABit(n) {
    i = 0
    while i < n {
        i = i + 1
    }
    return i
}

c = co WaitABit(10)
<: c.done
r = c.result
<: r
