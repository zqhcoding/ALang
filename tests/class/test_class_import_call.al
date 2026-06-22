# Test: class methods can call imported module functions
# without needing `extern` declarations.

import json

class JsonWorker {
    method ParseAndCount(text) {
        data = json.parse(text)
        return data.len
    }
    method Stringify(data) {
        return json.stringify(data)
    }
}

jw = JsonWorker()
text = '{"a": 1, "b": 2}'
n = jw.ParseAndCount(text)
assert(n == 2, "class method should call json.parse()")

data = {"x": 10}
s = jw.Stringify(data)
assert(s.len > 0, "class method should call json.stringify()")

<: "All import function call tests passed."
