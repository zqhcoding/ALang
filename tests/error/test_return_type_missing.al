#!al
# Test function missing return value error

function missing_return() : int {
  <: "No return statement"
}

missing_return()