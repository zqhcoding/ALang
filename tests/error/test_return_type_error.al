#!al
# Test function return type mismatch error

function WrongReturn() : int {
  return "string instead of int"
}

WrongReturn()