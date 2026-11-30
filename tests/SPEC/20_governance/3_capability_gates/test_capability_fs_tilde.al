#!al
# Gate path rules expand a leading ~ exactly like the fs and os modules, so
# a grant cannot be widened and a deny rule cannot be dodged by spelling the
# path with a tilde: the judged path and the written path are always the
# same string. The os-module arms pin that chDir/chmod act on the expanded
# path too (a grant really gets through, a deny really refuses). POSIX only
# - the fixture drives the child through a shell prefix that sets HOME.
import fs
import os
import sys
import gov_util

assert(sys.platform != "windows", "tilde gate rules are POSIX-only; run on a POSIX host")

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

child = dir + "/tilde_child.al"
HOME = "/tmp/alang_gate_tilde_home"
# The tilde path reaches the child SINGLE-QUOTED: an unquoted tilde word is
# expanded by the popen shell using the ORIGINAL home before the child even
# starts, which would test the shell instead of the gate. The child must
# receive the literal "~" spelling so the gate's own expansion is exercised.
TARGET = "'~/escape.txt'"
REAL = HOME + "/escape.txt"

# Fresh fixture home; the child runs with this HOME so a tilde path resolves
# into it and nowhere near the real user home.
try {
  fs.removeTree(HOME)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(HOME, true, false)

# 1) A grant covering this directory must NOT authorize the tilde path: the
#    gate judges the canonical home target, which lies outside the grant.
r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-write={dir} --allow-fs-read={dir} {child} {TARGET} 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("fs.write") >= 0,
       %"tilde path outside the grant must deny, got: {r}")
assert(!fs.exists(REAL), "the denied write must not land in the fixture home")
assert(!fs.exists(dir + "/~"), "no literal tilde directory may appear under the granted dir")

# 2) A deny rule on the fixture home wins over a whole-root grant when the
#    path arrives tilde-spelled.
r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-write=/ --deny-fs={HOME} {child} {TARGET} 2>&1")
assert(r.find("CapabilityError") >= 0, %"deny rule must win for the tilde path, got: {r}")
assert(!fs.exists(REAL), "the denied write must not land in the fixture home")

# 3) With the home itself granted, the same tilde path writes through.
r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-write={HOME} --allow-fs-read={HOME} {child} {TARGET} 2>&1")
assert(r.find("WROTE") >= 0, %"a grant covering the home must let the tilde path through, got: {r}")
assert(fs.exists(REAL) && fs.readFile(REAL) == "tilde", "the granted tilde write must land in the fixture home")

# 4-7) The os module must act on the SAME expanded path the gate judged:
#      a home grant lets a tilde-spelled chDir/chmod through and the syscall
#      lands in the fixture home; a home deny refuses both and leaves the
#      fixture untouched.
child2 = dir + "/os_tilde_child.al"
fs.mkDir(HOME + "/sub", true, false)
fs.writeFile(HOME + "/sub/mode.txt", "m")
fs.chmod(HOME + "/sub/mode.txt", 420)

r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-read={HOME} --allow-fs-write={HOME} {child2} chdir '~/sub' 2>&1")
assert(r.find("CapabilityError") < 0, %"a home grant must let the tilde chDir through, got: {r}")
assert(r.find("CWD=" + fs.realpath(HOME + "/sub")) >= 0,
       %"the tilde chDir must land in the fixture home subdir, got: {r}")

r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-read=/ --allow-fs-write=/ --deny-fs={HOME} {child2} chdir '~/sub' 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("fs.write") >= 0,
       %"a home deny must refuse the tilde chDir, got: {r}")

r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-read={HOME} --allow-fs-write={HOME} {child2} chmod '~/sub/mode.txt' 2>&1")
assert(r.find("MODE=384") >= 0, %"a home grant must let the tilde chmod through and change the mode, got: {r}")

fs.chmod(HOME + "/sub/mode.txt", 420)
r = os.popen(%"HOME={HOME} {bin} --permission --allow-fs-read=/ --allow-fs-write=/ --deny-fs={HOME} {child2} chmod '~/sub/mode.txt' 2>&1")
assert(r.find("CapabilityError") >= 0, %"a home deny must refuse the tilde chmod, got: {r}")
assert(fs.stat(HOME + "/sub/mode.txt").mode % 512 == 420, "the denied chmod must leave the mode untouched")

fs.removeTree(HOME)

<: "PASS: capability tilde path rules"
