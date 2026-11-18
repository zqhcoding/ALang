#!al
# Guiding error: 'catch (e)' carried over from JS/Python names the ALang form
# -- catch variables carry no parentheses (SPEC 8.1).
try {
  throw "x"
} catch (e) {
  print(e)
}
