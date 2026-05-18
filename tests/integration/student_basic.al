# Simple Student Example
# Use initializer syntax instead of constructor parameters
class Student {
    name = ""
    age = 0

    function show_name() {
        <: this.name
    }

    function show_age() {
        <: this.age
    }
}

# Use initializer syntax to create students
s1 = Student(name="Alice", age=20)
s2 = Student(name="Bob", age=21)

<: "Testing class:"
s1.show_name()
s1.show_age()
s2.show_name()
s2.show_age()