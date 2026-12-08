#!al
# Guard: path arity and link contracts. The strict-arity entries reject extra
# positional arguments with the same TypeError shape as relative and
# baseName (normalize, dirName, extName, parse, isAbsolute, toSlash,
# fromSlash, expandUser take exactly one path; sameFile takes exactly two),
# native functions reject keyword arguments, baseName rejects a third
# positional, and isLink reports true for a real symlink and for a broken
# symlink pointing at a missing target (lstat-based, POSIX only).
import path
import fs
import os
import sys

failures = ""

# Arm 1: strict-arity entries reject extra positionals.
raised = false
try {
    path.normalize("a/b", "c")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "normalize must reject extra positionals; "
}

for arm : ["dirName", "extName", "parse", "isAbsolute", "toSlash", "fromSlash", "expandUser"] {
    raised = false
    try {
        if arm == "dirName" {
            path.dirName("/a/b", "x")
        } else if arm == "extName" {
            path.extName("/a/b.txt", "x")
        } else if arm == "parse" {
            path.parse("/a/b", "x")
        } else if arm == "isAbsolute" {
            path.isAbsolute("/a", "x")
        } else if arm == "toSlash" {
            path.toSlash("a\\b", "x")
        } else if arm == "fromSlash" {
            path.fromSlash("a/b", "x")
        } else {
            path.expandUser("~", "x")
        }
    } catch e : TypeError {
        raised = true
    }
    if !raised {
        failures += arm + " must reject extra positionals; "
    }
}

raised = false
try {
    path.sameFile("/a", "/a", "/b")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "sameFile must reject a third positional; "
}

raised = false
try {
    path.isLink("/a", "x")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "isLink must reject extra positionals; "
}

raised = false
try {
    path.baseName("a", "b", "c")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "baseName must reject a third positional; "
}

# Arm 2: native functions reject keyword arguments.
raised = false
try {
    path.normalize(p = "/a/b")
} catch e : TypeError {
    raised = str(e).contains("keyword")
}
if !raised {
    failures += "native keyword call must raise the keyword TypeError; "
}

# Arm 3: isLink sees real and broken symlinks (POSIX only).
if sys.platform != "windows" {
    base = os.tmpDir() + "/probe_path_islink"
    if fs.exists(base) {
        fs.removeTree(base)
    }
    fs.mkDir(base)
    target = base + "/target.txt"
    fs.writeFile(target, "content")
    link = base + "/link.lnk"
    broken = base + "/broken.lnk"
    os.system("ln -s \"" + target + "\" \"" + link + "\"")
    os.system("ln -s \"" + base + "/missing.txt\" \"" + broken + "\"")
    if path.isLink(link) != true {
        failures += "isLink must detect a real symlink; "
    }
    if path.isLink(broken) != true {
        failures += "isLink must detect a broken symlink; "
    }
    if path.isLink(target) != false {
        failures += "isLink must be false for a regular file; "
    }
    fs.removeTree(base)
}

assert(failures == "", failures)
<: "test_path_extra_args_semantics: PASS"
