function wait_a_bit(n) {
    i = 0
    while i < n {
        i = i + 1
    }
    return i
}

c = co wait_a_bit(10)
<: c.done
r = c.result
<: r
