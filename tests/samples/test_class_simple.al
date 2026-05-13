# Simple class test

class Counter {
    function Counter() {
        this.count = 0
    }

    function inc() {
        this.count = this.count + 1
        return this.count
    }
}

c = Counter()
<: "Counter created"

v = c.inc()
<: "count = "
<: v