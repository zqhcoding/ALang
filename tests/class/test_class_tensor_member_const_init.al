#!al
# Test: a tensor-declared target cannot take its value from a compile-time
# constant. The constant carries no tensor payload, so binding one would
# either resurrect the historical silent null-tensor placeholder or fail in
# an unreachable dispatch arm. The contract is a loud compile-time rejection
# ("type mismatch ... expected 'tensor'") for both the class-member form and
# the local-variable form.
#
# The rejection is a frontend fatal, so the offending scripts cannot live in
# this file (it would fail its own compile). The parent writes each bad
# shape to a temp file, runs it in a child interpreter, and asserts the
# mismatch message appears and the success marker never does.

import os
import fs
import sys

tmp = os.getEnv("TMPDIR", os.getEnv("TEMP", ""))
if tmp == "" {
    tmp = ".tmp_tensor_member"
}
tmp = tmp + "/al_test_tensor_member_" + str(os.pid())
fs.mkDir(tmp, true, false)

memberSrc = "class T {\n    t : tensor = \"shape-hint\"\n}\nprint(\"CHILD_COMPILED\")\n"
localSrc = "t : tensor = \"shape-hint\"\nprint(\"CHILD_COMPILED\")\n"

memberPath = tmp + "/member.al"
localPath = tmp + "/local.al"
fs.writeFile(memberPath, memberSrc)
fs.writeFile(localPath, localSrc)

# The child compiles the bad shape and must die in the frontend with the
# mismatch diagnosis; reaching CHILD_COMPILED means the silent placeholder
# face came back.
memberOut = os.popen(%"{sys.executable} {memberPath} 2>&1", "r")
assert(memberOut.contains("type mismatch"),
    %"member form was not rejected:\n{memberOut}")
assert(memberOut.contains("tensor"),
    %"member rejection lost the tensor diagnosis:\n{memberOut}")
assert(!memberOut.contains("CHILD_COMPILED"),
    %"member form compiled silently:\n{memberOut}")

localOut = os.popen(%"{sys.executable} {localPath} 2>&1", "r")
assert(localOut.contains("type mismatch"),
    %"local form was not rejected:\n{localOut}")
assert(!localOut.contains("CHILD_COMPILED"),
    %"local form compiled silently:\n{localOut}")

fs.removeTree(tmp)
print("test_class_tensor_member_const_init: PASS")
