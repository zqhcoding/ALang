#!alang
# Test: String concatenation and basic operations

# Concatenate strings
function concat_three(a, b, c) {
  temp = a + b
  result = temp + c
  return result
}

# Build a message
function build_message(name, action) {
  prefix = "User "
  middle = " performed "
  suffix = " action"
  return concat_three(prefix, name, concat_three(middle, action, suffix))
}

# Test string operations
print("String Tests:")

print("Basic concat:")
s1 = "Hello" + " World"
print(s1)

print("Triple concat:")
s2 = concat_three("A", "B", "C")
print(s2)

print("Message builder:")
msg = build_message("Alice", "login")
print(msg)

print("Complex expression:")
final = "Result: " + build_message("Bob", "query")
print(final)

print("Done")