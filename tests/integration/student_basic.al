# Simple Student Example
class Student(name, age) {
    function Student(n, a) {
        this.name = n
        this.age = a
    }

    function show_name() {
        <: this.name
    }

    function show_age() {
        <: this.age
    }
}

s1 = Student("Alice", 20)
s2 = Student("Bob", 21)

<: "Testing class:"
s1.show_name()
s1.show_age()
s2.show_name()
s2.show_age()