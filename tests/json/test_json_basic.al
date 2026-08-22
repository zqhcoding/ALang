# Test json module
import json

# Parse a JSON object
d = json.parse('{"name": "Alice", "age": 30, "city": "NYC"}')
<: d["name"]
<: "\n"
<: d["age"]
<: "\n"
<: d["city"]
<: "\n"

# Parse a JSON array
arr = json.parse('[1, 2, 3, "hello", true, false, null]')
<: arr[0]
<: "\n"
<: arr[3]
<: "\n"

# Stringify a dict back to JSON
result = json.stringify(d)
<: result
<: "\n"

# Nested JSON
nested = json.parse('{"person": {"name": "Bob"}, "scores": [95, 88, 92]}')
<: nested["person"]["name"]
<: "\n"
<: nested["scores"][0]
<: "\n"

# loads/dumps aliases
d2 = json.loads('{"x": 10}')
<: d2["x"]
<: "\n"
<: json.dumps(d2)
<: "\n"