#!al

# class.al - classes: initializers, inheritance, and method dispatch.

class Person {
  name = "unknown"
  age = 0

  function Describe() {
    return %"{this.name}, age {this.age}"
  }
}

class Student(Person) {
  school = "none"

  function Describe() {
    return %"Student {this.school}: {this.name}"
  }
}

# Named initializer (unlisted attributes keep their defaults).
p = Person(name="Ada", age=36)
<: p.Describe() + "\n"

# Positional initializer: inherited attributes bind first, own attributes after.
s = Student("Lin", 20, "ALang High")
<: s.Describe() + "\n"

# Method dispatch follows the MRO: Student overrides Person.
students = [s, Student("Max", 21)]
for st : students {
  <: st.Describe() + "\n"
}

# Attributes are per-instance and freely writable.
s.age += 1
<: %"next year: {s.age}\n"
