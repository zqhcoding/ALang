# Simple Student Management Example
# Demonstrates: class with basic operations
# Use initializer syntax instead of constructor parameters

class Student {
    name = ""
    age = 0
    score = 0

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

# Create students using initializer syntax
s1 = Student(name="Alice", age=20, score=85)
s2 = Student(name="Bob", age=21, score=55)
s3 = Student(name="Charlie", age=19, score=72)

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