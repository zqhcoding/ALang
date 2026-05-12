#!alang
# Test: Comprehensive variable handling

# Global variables
global_int = 100
global_float = 3.14
global_str = "hello"

# Function that uses globals
function use_globals() {
  print(global_int)
  print(global_float)
  print(global_str)
  return global_int + 10
}

# Function with local variables
function local_test() {
  local_var = 5
  temp = local_var * 2
  print(temp)
  return temp
}

# Nested function calls
function nested() {
  result = use_globals() + local_test()
  print(result)
  return result
}

# Main execution
print("Testing variables:")
val1 = use_globals()
print(val1)
print("---")
val2 = local_test()
print(val2)
print("---")
val3 = nested()
print(val3)
print("---")
print("Done")