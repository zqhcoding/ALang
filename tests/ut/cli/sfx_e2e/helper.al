#!al
# Helper module for the self-extract (SFX) end-to-end fixture.
# Gets packed into the bundle manifest and preloaded by LoadBundleModules.

function Add(a, b) {
  return a + b
}

function Tag() {
  return "helper-v1"
}
