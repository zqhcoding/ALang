#!al
# Test multi-level path import: import a/b/c/module

import modules/services/api
import modules/services/v2/endpoints

function TestMultiLevelPath() {
  <: "Test multi-level path import:\n"

  <: %"  api.BASE_URL = {api.BASE_URL}\n"
  <: %"  api.get('/test') = {api.get('/test')}\n"

  <: %"  endpoints.VERSION = {endpoints.VERSION}\n"
  <: %"  endpoints.users() = {endpoints.users()}\n"

  assert(endpoints.users() == "/users/v2")
  if endpoints.users() == "/users/v2" {
    <: "  PASS: multi-level path import\n"
  }
}

<: "=== Multi-Level Path Import Tests ===\n"
TestMultiLevelPath()
<: "\n=== All Tests Completed ===\n"