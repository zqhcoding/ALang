#!al
# Guiding error: '__init__' carried over from Python reads like a constructor;
# ALang has no constructor protocol (SPEC 7.2) -- rejected at definition
# instead of compiling into a method that silently never runs.
class Point {
  x = 0

  function __init__(v) {
    x = v
  }
}
