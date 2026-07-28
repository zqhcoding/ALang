class Counter {
    count = 0
    function Inc() {
        count += 1
        return count
    }
}
c = Counter()
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + c.Inc()
    i = i + 1
}
assert(sum == 1125750)
<: sum