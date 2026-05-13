# Student Management System in A-Lang
# Demonstrates: class, arrays, functions, control flow

class Student(id, name, age, grade) {
    function Student(i, n, a, g) {
        this.id = i
        this.name = n
        this.age = a
        this.grade = g
    }

    function display() {
        <: "ID: " + this.id + ", Name: " + this.name + ", Age: " + this.age + ", Grade: " + this.grade
    }
}

# Management functions
students = ()

function add_student(id, name, age, grade) {
    s = Student(id, name, age, grade)
    # Note: Array append not yet supported, using workaround
    <: "Added student: " + name
    return s
}

function find_student(id) {
    count = students.len()
    i = 1
    while i <= count {
        s = students.get(i)
        if s.id == id {
            return s
        }
        i = i + 1
    }
    return students.get(1)  # Return first if not found
}

function display_all() {
    <: "=== Student List ==="
    count = students.len()
    i = 1
    while i <= count {
        s = students.get(i)
        s.display()
        i = i + 1
    }
}

# Test the system
s1 = add_student(101, "Alice", 20, 85)
s2 = add_student(102, "Bob", 21, 90)
s3 = add_student(103, "Charlie", 19, 78)

# Display all
students = (s1, s2, s3)
display_all()

# Find student
target = find_student(102)
<: "Found: "
target.display()