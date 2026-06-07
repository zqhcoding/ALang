function CountUp(start, limit) {
    while start < limit {
        start = start + 1
    }
    return start
}

c1 = co CountUp(0, 5)
c2 = co CountUp(10, 15)

<: c1.result + c2.result
