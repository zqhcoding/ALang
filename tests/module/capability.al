# Sibling-file fixture for the bare-name resolution guards: a user module
# deliberately named like the built-in capability governance facade
# (SPEC 27.9). The Probe marker and the module variable distinguish this
# file's members from the facade namespace, which exposes only
# query/request/revoke.

SIBLING_MARKER = "sibling-module"

function Probe() {
  return "ok:sibling"
}
