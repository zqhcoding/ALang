#!al
# Guard: the attributes of an error a callback raises survive the native
# call boundary of array.apply. A CapabilityError carries two attributes
# (capability and resource); after the nested call reports it as a pending
# error and array.apply re-raises it, both attributes must read the same as
# when the error is caught directly. The pending report handed the attribute
# names out as pointers into a growing array of name copies: the second name
# moved the first during a growth step and the first pointer went stale, so
# the re-raised error lost an attribute.
import os
import sys
import path

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/array_apply_capability_attrs_probe.al"
q = "\""
cmd = q + bin + q + " --permission --allow-native array --allow-native fs --allow-fs-read . " + q + child + q + " 2>&1"
r = os.popen(cmd)
println(r)
expected = " capability=fs.write resource=cap_denied_probe.txt"
assert(r.find("direct: CapabilityError" + expected) >= 0,
       "the denied write caught directly must report both attributes, got: " + r)
assert(r.find("via apply: CapabilityError" + expected) >= 0,
       "the denied write caught after array.apply must report both attributes, got: " + r)
println("PASS: error attributes survive the array.apply call boundary")
