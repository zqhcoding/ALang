#!al
# http.request validates the method token before anything is sent
import http

try {
    http.request("BAD METHOD", "http://127.0.0.1:1/")
    assert(false, "an invalid method token must throw ValueError")
} catch e : ValueError {
    assert(true)
}

try {
    http.request("", "http://127.0.0.1:1/")
    assert(false, "an empty method token must throw ValueError")
} catch e : ValueError {
    assert(true)
}

try {
    http.request(42, "http://127.0.0.1:1/")
    assert(false, "a non-str method must throw TypeError")
} catch e : TypeError {
    assert(true)
}

try {
    http.request("FOOBAR", "http://127.0.0.1:1/")
    assert(false, "a method outside the transport table must throw ValueError")
} catch e : ValueError {
    assert(true)
}
