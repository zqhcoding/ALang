#!al
# Module with private members: test internal access works without prefix

_secret = "internal data"
__internal_id = 7
public_name = "hello"

function _helper() {
  return _secret
}

function __deep_check() {
  return __internal_id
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

function get_id() {
  return __internal_id
}

function set_id(val) {
  __internal_id = val
  return __internal_id
}