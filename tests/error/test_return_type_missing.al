#!al
# Test function missing return value error

function MissingReturn() : int {
  <: "No return statement"
}

MissingReturn()