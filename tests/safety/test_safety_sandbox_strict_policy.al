#!al
# Guard: a sandbox policy is parsed strictly - a malformed document, a
# trailing garbage tail, an unknown key, a repeated key, a wrong value type
# or an unsupported value fails the run closed with a diagnostic before any
# script code runs; both documented shapes of a path list stay accepted.
import fs
import os
import path
import sys

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/sandbox_strict_child.al"
scratch = fs.realpath(os.mkTmpDir()).replace("\\", "/")
nullDev = sys.platform == "windows" ? "nul" : "/dev/null"

function MustFail(label, policy) {
    policyPath = scratch + "/policy.json"
    fs.writeFile(policyPath, policy)
    r = os.popen("\"" + bin + "\" --bytecode-cache=disable --sandbox-os=\"" + policyPath + "\" \"" + child +
                 "\" 2>&1")
    assert(r.find("sandbox-os:") >= 0, label + " must fail with a diagnostic: " + r)
    assert(r.find("sandbox policy") >= 0 || r.find("cannot open") >= 0,
           label + " diagnostic must name the policy: " + r)
    assert(r.find("SANDBOX-OK") < 0 && r.find("sandbox_applied") < 0,
           label + " must not run the script: " + r)
}

function MustPass(label, policy) {
    policyPath = scratch + "/policy_ok.json"
    fs.writeFile(policyPath, policy)
    r = os.system("\"" + bin + "\" --bytecode-cache=disable --sandbox-os=\"" + policyPath + "\" \"" + child +
                  "\" >" + nullDev + " 2>&1")
    if r != 0 {
        # A host without a usable backend (no Landlock LSM) fail-closes every
        # valid policy too; the accept-shape assertions then cannot run here.
        detail = os.popen("\"" + bin + "\" --bytecode-cache=disable --sandbox-os=\"" + policyPath + "\" \"" +
                          child + "\" 2>&1")
        if detail.find("cannot be enforced") >= 0 || detail.find("unavailable") >= 0 {
            return false
        }
        assert(false, label + " must parse and run: " + detail)
    }
    return true
}

fsBody = "\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch + "\"]}"

# A truncated document and a garbage tail are not policies.
MustFail("truncated JSON", "{\"version\":1,\"fs\":{\"read\":[\"/\"]}")
MustFail("trailing garbage", "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch + "\"]}} trailing")
MustFail("non-object document", "[1,2,3]")

# Unknown and repeated keys are refused, never ignored.
MustFail("unknown top-level key", "{\"version\":1," + fsBody + ",\"netw\":\"none\"}")
MustFail("unknown fs key", "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"hidden\":[\"/tmp\"],\"write\":[\"" + scratch +
                           "\"]}}")
MustFail("duplicate top-level key", "{\"version\":1,\"version\":2," + fsBody + "}")
MustFail("duplicate fs key", "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"read\":[\"/tmp\"],\"write\":[\"" + scratch +
                             "\"]}}")

# Wrong value types.
MustFail("fs not an object", "{\"version\":1,\"fs\":[\"/\"]}")
MustFail("net not a string", "{\"version\":1," + fsBody + ",\"net\":0}")
MustFail("unsupported net mode", "{\"version\":1," + fsBody + ",\"net\":\"sometimes\"}")
MustFail("display as a string", "{\"version\":1," + fsBody + ",\"display\":\"true\"}")
MustFail("exec of a number", "{\"version\":1,\"fs\":{\"read\":[\"/\"]},\"exec\":7}")
MustFail("fs.read of a number", "{\"version\":1,\"fs\":{\"read\":1,\"write\":[\"" + scratch + "\"]}}")

# Version discipline.
MustFail("version as a string", "{\"version\":\"1\"," + fsBody + "}")
MustFail("missing version", "{" + fsBody + "}")
MustFail("future version", "{\"version\":2," + fsBody + "}")

# Both documented shapes of a path list stay accepted.
shapeA = MustPass("array form", "{\"version\":1," + fsBody + "}")
shapeB = MustPass("single string form", "{\"version\":1,\"fs\":{\"read\":\"/\",\"write\":\"" + scratch + "\"}}")
if !shapeA || !shapeB {
    print("SKIP safety sandbox strict policy (the platform backend cannot enforce a valid policy)")
    fs.removeTree(scratch)
} else {
    fs.removeTree(scratch)
    print("PASS safety sandbox strict policy")
}
