# Student Management System in A-Lang
# Demonstrates: class, arrays, functions, control flow
# Use initializer syntax instead of constructor parameters

class Student {
    id = 0
    name = ""
    age = 0
    grade = 0

    function display() {
        <: "ID: " + this.id + ", Name: " + this.name + ", Age: " + this.age + ", Grade: " + this.grade
    }
}

# Management functions
students = []

function add_student(id, name, age, grade) {
    s = Student(id=id, name=name, age=age, grade=grade)
    <: "Added student: " + name
    return s
}

function display_all(students) {
    <: "=== Student List ==="
    # Use for loop to iterate
    for s : students {
        s.display()
    }
}

# Test the system
s1 = add_student(101, "Alice", 20, 85)
s2 = add_student(102, "Bob", 21, 90)
s3 = add_student(103, "Charlie", 19, 78)

# Display all
students = [s1, s2, s3]
display_all(students)

# Find student by checking array elements
target = students[1]  # Bob
<: "Found: "
target.display()