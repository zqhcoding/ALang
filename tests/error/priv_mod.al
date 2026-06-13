#!al
# Module with private members for error testing
_secret = 42
public_val = "hello"

function _helper() {
  return "secret"
}

function public_func() {
  return _helper()
}