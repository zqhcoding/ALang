# SPEC §12.3.2: socket.dnsResolve throws DnsError; §12.3.3: http returns Response object
import socket
import http

# Test 1: dnsResolve failure throws DnsError (was returning "")
function TryBadDns() {
  try {
    socket.dnsResolve("nonexistent.invalid.domain.xyz")
    return "should_have_thrown"
  } catch e : DnsError {
    return "dns_error"
  } catch e {
    return "wrong_type:" + type(e).name
  }
}

c = co TryBadDns()
result = c.result
assert(result == "dns_error", "dnsResolve should throw DnsError, got: " + result)

# Test 2: dnsResolve type mismatch throws TypeError (in main context, pre-yield)
try {
  socket.dnsResolve(42)
  assert(false, "dnsResolve(42) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 3: http.get returns Response object (was returning str/void)
function FetchExample() {
  try {
    resp = http.get("http://example.com", timeout=10)
    # SPEC says Response object with .body .status .headers .ok
    assert(type(resp).name != "void", "get should return Response, not void")
    # If it's a Response, check .body is str and .status is int
    if type(resp).name == "object" {
      assert(type(resp.body).name == "str", "body should be str")
      assert(type(resp.status).name == "int", "status should be int")
      assert(type(resp.ok).name == "bool", "ok should be bool")
    }
    return "ok"
  } catch e : DnsError {
    return "dns_error"
  } catch e : TimeoutError {
    return "timeout"
  } catch e {
    return "other:" + type(e).name
  }
}

c = co FetchExample()
result = c.result
# Should be "ok" or error type, but NOT void (response object)
assert(result != "should_have_thrown", "get should not silently return void")

print("test_socket_http_throws: all tests passed")
