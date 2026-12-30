#!al
# Guard: the JSON parser accepts a well-formed sandbox policy document and
# rejects an unbalanced one. A policy holds a nested "fs" object with two
# string arrays and one more top-level key after it. The same text without
# the closing brace of the "fs" object is not JSON and must raise
# JSONDecodeError; the parser is the sandbox policy loader's only reader.

import json

doc = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev","/sys"],' +
       '"write":["/tmp/al_d516f70a6cf427ae"]},"net":"none"}'
policy = json.parse(doc)
assert(policy.version == 1, "the policy document must parse")
assert(len(policy.fs.read) == 6, %"the read array must hold 6 entries: {len(policy.fs.read)}")
assert(policy.fs.write[0] == "/tmp/al_d516f70a6cf427ae", "the write entry must round-trip")
assert(policy.net == "none", "the trailing key must round-trip")

short = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev"],' +
        '"write":["/tmp/al_d516f70a6cf427ae"]},"net":"none"}'
shortPolicy = json.parse(short)
assert(len(shortPolicy.fs.read) == 5, "the shorter policy document must parse")

# The unbalanced text: two opening braces, one closing brace.
unbalanced = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev","/sys"],' +
             '"write":["/tmp/al_d516f70a6cf427ae"],"net":"none"}'
raised = false
errorPosition = -1
try {
    json.parse(unbalanced)
} catch e : JSONDecodeError {
    raised = true
    errorPosition = e.position
}
assert(raised, "a document missing a closing brace must be rejected")
assert(errorPosition == len(unbalanced) - 1, %"the error must point at the last byte: {errorPosition}")

println("PASS json parse accepts a balanced policy document and rejects an unbalanced one")
