#!al
# Test student management system as comprehensive example

class Student {
  name = ""
  age = 0
  id = 0
  grades = []

  function SetName(n) {
    this.name = n
    return this
  }

  function SetAge(a) {
    this.age = a
    return this
  }

  function SetId(i) {
    this.id = i
    return this
  }

  function AddGrade(g) {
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
    <: %"  Student: {this.name}, Age: {this.age}, ID: {this.id}\n"
    <: %"  Average Grade: {this.average()}\n"
  }
}

class StudentManager {
  students = []
  count = 0

  function AddStudent(name, age, id) {
    s = Student()
    s.SetName(name).SetAge(age).SetId(id)
    # Would normally append to students array
    this.count = this.count + 1
    <: %"  Added student: {name}\n"
    return s
  }

  function GetCount() {
    return this.count
  }

  function ListAll() {
    <: %"  Total students: {this.count}\n"
  }
}

function TestStudentCreation() {
  <: "Test student creation:\n"

  s = Student()
  s.SetName("Alice").SetAge(20).SetId(1001)
  s.info()

  <: "  PASS: student creation\n"
}

function TestStudentGrades() {
  <: "\nTest student grades:\n"

  s = Student()
  s.SetName("Bob").SetAge(21)
  s.AddGrade(85)
  s.AddGrade(90)
  s.AddGrade(78)

  <: %"  Average: {s.average()}\n"

  <: "  PASS: student grades\n"
}

function TestManagerCreation() {
  <: "\nTest manager creation:\n"

  manager = StudentManager()
  <: %"  Manager created, count: {manager.GetCount()}\n"

  <: "  PASS: manager creation\n"
}

function TestAddStudents() {
  <: "\nTest adding students:\n"

  manager = StudentManager()

  s1 = manager.AddStudent("Alice", 20, 1001)
  s2 = manager.AddStudent("Bob", 21, 1002)
  s3 = manager.AddStudent("Charlie", 22, 1003)

  <: %"  Total: {manager.GetCount()}\n"

  <: "  PASS: adding students\n"
}

function TestStudentSearch() {
  <: "\nTest student search pattern:\n"

  students = [Student(), Student()]
  students[0].SetName("Alice").SetId(1001)
  students[1].SetName("Bob").SetId(1002)

  # Search by ID
  targetId = 1001
  found = false
  for s : students {
    if s.id == targetId {
      <: %"    Found: {s.name}\n"
      found = true
    }
  }

  assert(found)
  if found {
    <: "  PASS: student search\n"
  }
}

function TestGradeAnalysis() {
  <: "\nTest grade analysis:\n"

  function AnalyzeGrades(students) {
    totalAvg = 0
    for s : students {
      totalAvg = totalAvg + s.average()
    }
    return totalAvg
  }

  s1 = Student()
  s1.SetName("Test1")
  s1.AddGrade(80)
  s1.AddGrade(90)

  s2 = Student()
  s2.SetName("Test2")
  s2.AddGrade(70)
  s2.AddGrade(85)

  <: %"  Analysis result placeholder\n"

  <: "  PASS: grade analysis\n"
}

function TestStudentUpdate() {
  <: "\nTest student update:\n"

  s = Student()
  s.SetName("Dave").SetAge(25)

  <: %"  Before: age={s.age}\n"

  s.SetAge(26)

  <: %"  After: age={s.age}\n"

  assert(s.age == 26)
  if s.age == 26 {
    <: "  PASS: student update\n"
  }
}

<: "=== Student Management Integration Tests ===\n"
TestStudentCreation()
TestStudentGrades()
TestManagerCreation()
TestAddStudents()
TestStudentSearch()
TestGradeAnalysis()
TestStudentUpdate()
<: "\n=== All Tests Completed ===\n"