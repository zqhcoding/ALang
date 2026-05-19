#!al
# Test function return type mismatch error

function wrong_return() : int {
  return "string instead of int"
}

wrong_return()