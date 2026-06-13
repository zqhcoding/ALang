#!al
# Module with private members for error testing
_secret = 42
__internal_id = "hidden"
public_val = "hello"

function _helper() {
  return "secret"
}

function __deep_check() {
  return __internal_id
}

function public_func() {
  return _helper()
}