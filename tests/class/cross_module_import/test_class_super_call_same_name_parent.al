#!al
# Guard: an explicit parent call (Parent.Method() inside a subclass body)
# runs the method of the class the import binding names, in both call forms
# (the alias form `BasePanel.Alias()` and the namespace form
# `base.Panel.Namespace()`). The subclass here carries the same class name
# as its parent class, which is defined in another module, and overrides the
# methods it calls on the parent.
#
# The target class of an explicit parent call is looked up by class name, and
# a program can hold two classes with one name. Whichever module was loaded
# later owns the name at the call site: when the subclass module is the later
# one, the explicit call returns to the subclass's own override instead of
# the parent method and recurses until the recursion limit.
#
# Module load order is not fixed. A first run of an entry file compiles the
# whole import closure and loads the module codes in the compiler's table
# order. A second run of the same entry file reuses its bytecode cache and
# loads each module when its import statement executes, so an earlier
# `import mods/base` puts the parent module ahead of the subclass module.
#
# The fixture is written to a scratch directory and run twice. Both runs must
# print `child:base` for both call forms:
#   run 1: no caches, every module compiled from source
#   run 2: entry cache present, modules loaded in import-statement order
# Defect record: reviews/issues/issue_551_cross_session_class_binding_super_call_20261222.md
import fs
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
    binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_super_call_same_name_" + str(os.pid()))
if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
modsDir = path.join(scratch, "mods")
fs.mkDir(modsDir)

fs.writeFile(path.join(modsDir, "base.al"), "class Panel {\n" +
    "    function Alias() {\n" +
    "        return \"base\"\n" +
    "    }\n" +
    "    function Namespace() {\n" +
    "        return \"base\"\n" +
    "    }\n" +
    "}\n")
fs.writeFile(path.join(modsDir, "child.al"), "import base\n" +
    "import base.Panel as BasePanel\n" +
    "\n" +
    "class Panel(BasePanel) {\n" +
    "    function Alias() {\n" +
    "        return \"child:\" + BasePanel.Alias()\n" +
    "    }\n" +
    "    function Namespace() {\n" +
    "        return \"child:\" + base.Panel.Namespace()\n" +
    "    }\n" +
    "}\n")
fs.writeFile(path.join(scratch, "main.al"), "import mods/base\n" +
    "import mods/child\n" +
    "\n" +
    "c = child.Panel()\n" +
    "<: c.Alias() + \"\\n\"\n" +
    "<: c.Namespace() + \"\\n\"\n")

expected = "child:base\nchild:base\n"
entry = path.join(scratch, "main.al")
failures = ""
try {
    # Run 1: every module is compiled and loaded from source.
    r1 = os.popen("\"" + exe + "\" \"" + entry + "\" 2>&1", "r")
    if r1.find(expected) < 0 {
        failures += "source-compiled run: expected both call forms to print child:base, got: " + r1 + "; "
    }
    assert(fs.exists(path.join(scratch, ".alc")), "the first run must leave an entry-directory bytecode cache")

    # Run 2: the entry file loads from its cache, modules load in import order.
    r2 = os.popen("\"" + exe + "\" \"" + entry + "\" 2>&1", "r")
    if r2.find(expected) < 0 {
        failures += "cached-entry run: expected both call forms to print child:base, got: " + r2 + "; "
    }
} finally {
    fs.removeTree(scratch)
}

assert(failures == "", failures)
<: "PASS: explicit parent call keeps its target class under either module load order\n"
