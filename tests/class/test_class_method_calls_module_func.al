import json

_B36 = "0123456789abcdefghijklmnopqrstuvwxyz"

function HelperFunc() {
    return [1, 2, 3]
}

function JsonHelper(text) {
    return json.parse(text)
}

class TestManager {
    cache = {}
    loaded = false

    method Get() {
        if loaded { return cache }
        data = HelperFunc()
        cache = {"data": data}
        loaded = true
        return cache
    }

    method Parse(text) {
        return JsonHelper(text)
    }

    method GetB36() {
        return _B36
    }
}

tm = TestManager()
result = tm.Get()
assert(result["data"].len == 3, "Get should call module helper")
assert(tm.loaded == true, "loaded flag should be set")

r2 = tm.Get()
assert(r2["data"].len == 3, "second Get should return cached")

text = '{"key": "val"}'
parsed = tm.Parse(text)
assert(parsed["key"] == "val", "Parse should call json helper")

b36 = tm.GetB36()
assert(b36.len == 36, "should access module-level constant")

<: "all class method calls module func tests passed"
