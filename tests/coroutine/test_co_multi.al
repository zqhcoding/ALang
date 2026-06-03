function count_up(start, limit) {
    while start < limit {
        start = start + 1
    }
    return start
}

c1 = co count_up(0, 5)
c2 = co count_up(10, 15)

<: c1.result + c2.result
