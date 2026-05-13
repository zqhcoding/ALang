# Test class with methods

class Counter(start) {
    function Counter(s) {
        this.value = s
    }

    function increment() {
        this.value = this.value + 1
    }

    function decrement() {
        this.value = this.value - 1
    }

    function get_value() {
        return this.value
    }

    function show() {
        <: this.value
    }
}

# Test Counter class
c = Counter(10)
c.show()

c.increment()
c.show()

c.increment()
c.increment()
c.show()

c.decrement()
c.show()

<: c.get_value()