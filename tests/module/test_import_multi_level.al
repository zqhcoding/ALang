#!al
# Test multi-level path import: import a/b/c/module

import modules/services/api
import modules/services/v2/endpoints

function test_multi_level_path() {
  <: "Test multi-level path import:\n"

  <: f"  api.BASE_URL = {api.BASE_URL}\n"
  <: f"  api.get('/test') = {api.get('/test')}\n"

  <: f"  endpoints.VERSION = {endpoints.VERSION}\n"
  <: f"  endpoints.users() = {endpoints.users()}\n"

  assert(endpoints.users() == "/users/v2")
  if endpoints.users() == "/users/v2" {
    <: "  PASS: multi-level path import\n"
  }
}

<: "=== Multi-Level Path Import Tests ===\n"
test_multi_level_path()
<: "\n=== All Tests Completed ===\n"