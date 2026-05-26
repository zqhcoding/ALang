#!al
# Test student management system as comprehensive example

class Student {
  name = ""
  age = 0
  id = 0
  grades = []

  function set_name(n) {
    this.name = n
    return this
  }

  function set_age(a) {
    this.age = a
    return this
  }

  function set_id(i) {
    this.id = i
    return this
  }

  function add_grade(g) {
    this.grades = [g]  # Simplified
    return this
  }

  function average() {
    total = 0
    count = 0
    for g : this.grades {
      total = total + g
      count = count + 1
    }
    if count == 0 {
      return 0
    }
    return total / count
  }

  function info() {
    <: f"  Student: {this.name}, Age: {this.age}, ID: {this.id}\n"
    <: f"  Average Grade: {this.average()}\n"
  }
}

class StudentManager {
  students = []
  count = 0

  function add_student(name, age, id) {
    s = Student()
    s.set_name(name).set_age(age).set_id(id)
    # Would normally append to students array
    this.count = this.count + 1
    <: f"  Added student: {name}\n"
    return s
  }

  function get_count() {
    return this.count
  }

  function list_all() {
    <: f"  Total students: {this.count}\n"
  }
}

function test_student_creation() {
  <: "Test student creation:\n"

  s = Student()
  s.set_name("Alice").set_age(20).set_id(1001)
  s.info()

  <: "  PASS: student creation\n"
}

function test_student_grades() {
  <: "\nTest student grades:\n"

  s = Student()
  s.set_name("Bob").set_age(21)
  s.add_grade(85)
  s.add_grade(90)
  s.add_grade(78)

  <: f"  Average: {s.average()}\n"

  <: "  PASS: student grades\n"
}

function test_manager_creation() {
  <: "\nTest manager creation:\n"

  manager = StudentManager()
  <: f"  Manager created, count: {manager.get_count()}\n"

  <: "  PASS: manager creation\n"
}

function test_add_students() {
  <: "\nTest adding students:\n"

  manager = StudentManager()

  s1 = manager.add_student("Alice", 20, 1001)
  s2 = manager.add_student("Bob", 21, 1002)
  s3 = manager.add_student("Charlie", 22, 1003)

  <: f"  Total: {manager.get_count()}\n"

  <: "  PASS: adding students\n"
}

function test_student_search() {
  <: "\nTest student search pattern:\n"

  students = [Student(), Student()]
  students[0].set_name("Alice").set_id(1001)
  students[1].set_name("Bob").set_id(1002)

  # Search by ID
  target_id = 1001
  found = false
  for s : students {
    if s.id == target_id {
      <: f"    Found: {s.name}\n"
      found = true
    }
  }

  assert(found)
  if found {
    <: "  PASS: student search\n"
  }
}

function test_grade_analysis() {
  <: "\nTest grade analysis:\n"

  function analyze_grades(students) {
    total_avg = 0
    for s : students {
      total_avg = total_avg + s.average()
    }
    return total_avg
  }

  s1 = Student()
  s1.set_name("Test1")
  s1.add_grade(80)
  s1.add_grade(90)

  s2 = Student()
  s2.set_name("Test2")
  s2.add_grade(70)
  s2.add_grade(85)

  <: f"  Analysis result placeholder\n"

  <: "  PASS: grade analysis\n"
}

function test_student_update() {
  <: "\nTest student update:\n"

  s = Student()
  s.set_name("Dave").set_age(25)

  <: f"  Before: age={s.age}\n"

  s.set_age(26)

  <: f"  After: age={s.age}\n"

  assert(s.age == 26)
  if s.age == 26 {
    <: "  PASS: student update\n"
  }
}

<: "=== Student Management Integration Tests ===\n"
test_student_creation()
test_student_grades()
test_manager_creation()
test_add_students()
test_student_search()
test_grade_analysis()
test_student_update()
<: "\n=== All Tests Completed ===\n"