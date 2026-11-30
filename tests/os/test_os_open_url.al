# os.openUrl argument validation. The launch itself needs a desktop session
# and is covered by the manual handover case; here only the refusal paths are
# asserted so the suite never opens a browser.
import os

function Expect(kind, thunk) {
    try {
        thunk()
        return "no_error"
    } catch e : TypeError {
        return "type"
    } catch e : ValueError {
        return "value"
    } catch e : OSError {
        return "oserror"
    } catch e {
        return "wrong:" + type(e).name
    }
}

a1 = Expect("type", function() { return os.openUrl(42) })
assert(a1 == "type", "non-str url: " + a1)

a2 = Expect("type", function() { return os.openUrl() })
assert(a2 == "type", "missing url: " + a2)

a3 = Expect("value", function() { return os.openUrl("") })
assert(a3 == "value", "empty url: " + a3)

a4 = Expect("value", function() { return os.openUrl("https://example.com/\r\nX: 1") })
assert(a4 == "value", "url with CRLF: " + a4)

a5 = Expect("value", function() { return os.openUrl("https://example.com/\x01") })
assert(a5 == "value", "url with a control byte: " + a5)

print("test_os_open_url: PASS")
