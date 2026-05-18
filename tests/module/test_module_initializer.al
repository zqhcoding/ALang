#!al
# Test module initializer syntax: (name=val) pairs only

function test_module_import_no_initializer() {
  import module_test_a
  <: f"  module_test_a.PI = {module_test_a.PI}\n"
  <: f"  module_test_a.VERSION = {module_test_a.VERSION}\n"
}

function test_module_import_with_initializer() {
  import module_test_a(PI=2.718)
  <: f"  module_test_a(PI=...).PI = {module_test_a.PI}\n"
  <: f"  module_test_a(PI=...).VERSION = {module_test_a.VERSION}\n"
}

function test_module_import_multiple_pairs() {
  import module_test_a(PI=3.0, VERSION="2.0")
  <: f"  module_test_a(PI=..., VERSION=...).PI = {module_test_a.PI}\n"
  <: f"  module_test_a(PI=..., VERSION=...).VERSION = {module_test_a.VERSION}\n"
}

test_module_import_no_initializer()
test_module_import_with_initializer()
test_module_import_multiple_pairs()