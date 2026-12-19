#!al
# Guard: a checkout that keeps only .alc caches (sources deleted) must either
# run correctly or refuse cleanly. Under a cross-module class-inheritance
# layout the fallback used to execute stale bytecode with a broken inherited
# attribute layout: the child class reported "has no attribute" for an
# attribute the base class defines. Self-child pattern with a scratch project.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_alc_inherit_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

base = 'class Base {\n    level = 42\n    function lv() {\n        return this.level\n    }\n}\n'
child = 'import base.Base as Base\nclass Child(Base) {\n}\n'
main = 'import child\nprintln("LV=" + str(child.Child().lv()))\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/base.al", base)
    fs.writeFile(scratch + "/child.al", child)
    fs.writeFile(scratch + "/main.al", main)
    out1 = os.popen(%"cd {scratch} && {exe} main.al 2>&1", "r")
    assert(out1.contains("LV=42"), "warm project must run: " + out1)
    fs.removeFile(scratch + "/base.al")
    out2 = os.popen(%"cd {scratch} && {exe} main.al 2>&1", "r")
    assert(out2.contains("LV=42"), "alc-only fallback corrupted the inherited layout: " + out2)
} finally {
    fs.removeTree(scratch)
}
println("PASS alc only inherited layout")
