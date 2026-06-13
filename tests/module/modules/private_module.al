#!al
# Module with private members (prefixed with _)

_secret = "internal data"
public_name = "hello"

function _helper() {
  return _secret
}

function public_func() {
  return _helper()
}

function get_secret() {
  return _secret
}

function set_secret(val) {
  _secret = val
  return _secret
}