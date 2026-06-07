#!al
# Test module initializer syntax: (name=val) pairs only

function TestModuleImportNoInitializer() {
  import module_test_a
  <: %"  module_test_a.PI = {module_test_a.PI}\n"
  <: %"  module_test_a.VERSION = {module_test_a.VERSION}\n"
}

function TestModuleImportWithInitializer() {
  import module_test_a(PI=2.718)
  <: %"  module_test_a(PI=...).PI = {module_test_a.PI}\n"
  <: %"  module_test_a(PI=...).VERSION = {module_test_a.VERSION}\n"
}

function TestModuleImportMultiplePairs() {
  import module_test_a(PI=3.0, VERSION="2.0")
  <: %"  module_test_a(PI=..., VERSION=...).PI = {module_test_a.PI}\n"
  <: %"  module_test_a(PI=..., VERSION=...).VERSION = {module_test_a.VERSION}\n"
}

TestModuleImportNoInitializer()
TestModuleImportWithInitializer()
TestModuleImportMultiplePairs()