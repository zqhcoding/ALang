#!al
# Guard: --pack-dir copies a directory tree into the packed payload with
# its subdirectory layout, so files that share a name (a license file named
# LICENSE in several directories) all reach the extraction root. The packed
# app reports the files it finds below AL_APP_DIR. A directory entry whose
# name is not payload-safe (it contains a backslash on POSIX) fails the pack
# instead of being placed.
import os
import fs
import sys

function Run(cmd) {
    return os.popen(cmd + " 2>&1")
}

function Main() {
    bin = sys.executable
    scratch = os.mkTmpDir()
    buildDir = fs.realpath(scratch + "/build")
    fs.mkDir(buildDir, true, false)
    appSource = buildDir + "/packed_dir_app.al"
    artifact = scratch + "/packed_dir_app"
    tree = buildDir + "/licenses"
    fs.mkDir(tree + "/alang/LICENSES", true, false)
    fs.mkDir(tree + "/aui", true, false)
    fs.writeFile(tree + "/alang/LICENSE", "alang license\n")
    fs.writeFile(tree + "/aui/LICENSE", "aui license\n")
    fs.writeFile(tree + "/alang/LICENSES/notice.txt", "notice\n")
    fs.writeFile(appSource, "import os\nimport fs\n\nroot = os.getEnv(\"AL_APP_DIR\", \"\")\nreport = \"REPORT:\"\nfor rel : [\"alang/LICENSE\", \"aui/LICENSE\", \"alang/LICENSES/notice.txt\"] {\n    p = root + \"/\" + rel\n    report += \" \" + rel + \"=\" + (fs.exists(p) ? fs.readFile(p).trim() : \"missing\")\n}\nprint(report)\n")

    packOut = Run("\"" + bin + "\" -o \"" + artifact + "\" --app-tag alpackdir --pack --pack-dir \"" + tree + "\" \"" + appSource + "\"")
    # The packer appends .exe to the output name on Windows (the -o contract:
    # `dist/lama` packs to `dist/lama(.exe)`), so the artifact check and the
    # run below use the suffixed name there.
    packed = sys.platform == "windows" ? artifact + ".exe" : artifact
    assert(fs.exists(packed), "packing with --pack-dir produced no artifact: " + packOut)

    out = Run("\"" + packed + "\"")
    start = out.find("REPORT:")
    assert(start >= 0, "the packed app did not print its report: " + out)
    assert(out.find("alang/LICENSE=alang license") >= 0, "the nested file lost its path or content: " + out)
    assert(out.find("aui/LICENSE=aui license") >= 0, "the second file with the same name is missing: " + out)
    assert(out.find("alang/LICENSES/notice.txt=notice") >= 0, "the file two levels down is missing: " + out)

    # A tree holding an entry name the payload rejects fails the pack with
    # a message naming the entry.
    badTree = buildDir + "/bad"
    fs.mkDir(badTree + "/x", true, false)
    fs.writeFile(badTree + "/x/ok.txt", "ok\n")
    if sys.platform != "windows" {
        fs.writeFile(badTree + "/a\\b.txt", "unsafe\n")
        badArtifact = scratch + "/packed_dir_bad"
        badOut = Run("\"" + bin + "\" -o \"" + badArtifact + "\" --app-tag alpackdir --pack --pack-dir \"" + badTree + "\" \"" + appSource + "\"")
        assert(!fs.exists(badArtifact), "a tree with an unsafe entry name produced an artifact: " + badOut)
        assert(badOut.find("a\\b.txt") >= 0, "the pack error does not name the rejected entry: " + badOut)
    }
    fs.removeTree(scratch)
    print("PASS pack dir layout")
}

Main()
