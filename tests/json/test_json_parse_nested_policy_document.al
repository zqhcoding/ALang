#!al
# Guard: the JSON parser accepts every valid document. A sandbox policy
# shaped like the one the sandbox guards write (two string arrays inside an
# object, one more key after it) was rejected with a parse error while the
# same keys in another order or a shorter document parsed. The document is
# valid JSON; the rejection came from the vendored cJSON 1.7.18 parser.

import json

doc = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev","/sys"],' +
       '"write":["/tmp/al_d516f70a6cf427ae"],"net":"none"}'
policy = json.parse(doc)
assert(policy.version == 1, "the policy document must parse")
assert(len(policy.fs.read) == 6, %"the read array must hold 6 entries: {len(policy.fs.read)}")
assert(policy.fs.write[0] == "/tmp/al_d516f70a6cf427ae", "the write entry must round-trip")
assert(policy.net == "none", "the trailing key must round-trip")

short = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev"],' +
        '"write":["/tmp/al_d516f70a6cf427ae"],"net":"none"}'
shortPolicy = json.parse(short)
assert(len(shortPolicy.fs.read) == 5, "the shorter policy document must parse")
println("PASS json parse accepts nested policy documents")
