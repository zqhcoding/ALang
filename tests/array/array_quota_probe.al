#!al
import array
try {
  array.arange(0, 1000000, 1)
  print("OK")
} catch e : ValueError {
  print("QUOTA refused: " + e.message)
}
