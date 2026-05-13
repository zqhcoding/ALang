# Simple Student Management Example
# Demonstrates: class with basic operations

class Student(name, age, score) {
    function Student(n, a, s) {
        this.name = n
        this.age = a
        this.score = s
    }

    function display() {
        <: "Student: " + this.name + ", Age: " + this.age + ", Score: " + this.score
    }

    function is_passed() {
        if this.score >= 60 {
            return 1
        }
        return 0
    }
}

# Create students
s1 = Student("Alice", 20, 85)
s2 = Student("Bob", 21, 55)
s3 = Student("Charlie", 19, 72)

# Display students
<: "=== Student List ==="
s1.display()
s2.display()
s3.display()

# Check passing status
<: "=== Pass/Fail ==="
if s1.is_passed() == 1 {
    <: "Alice: Passed"
} else {
    <: "Alice: Failed"
}

if s2.is_passed() == 1 {
    <: "Bob: Passed"
} else {
    <: "Bob: Failed"
}

if s3.is_passed() == 1 {
    <: "Charlie: Passed"
} else {
    <: "Charlie: Failed"
}