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

function PublicFunc() {
  return _helper()
}

function GetSecret() {
  return _secret
}

function SetSecret(val) {
  extern _secret
  _secret = val
  return _secret
}

function GetId() {
  return __internal_id
}

function SetId(val) {
  __internal_id = val
  return __internal_id
}