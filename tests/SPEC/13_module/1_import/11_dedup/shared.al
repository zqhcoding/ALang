#!al
counter = 0
function increment() {
  extern counter
  counter = counter + 1
  return counter
}
function getCounter() {
  return counter
}
