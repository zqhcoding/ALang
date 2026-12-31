#!al
# Guard: packed-entry contracts for the verification runtime. A packed
# single-file app forwards its arguments, exposes the deployment-form
# environment injected by the runner and never reads AL_OPTIONS, while the
# inherited policy channel of a governed run reaches the embedded program as
# a locked baseline and is reported on stderr. Running the packed app also
# compiles nothing, so no bytecode cache appears anywhere in the workspace
# when it runs; only the source-build directory may hold one (from compiling
# the entry script).
import os
import fs
import sys
import path

function NoAlcOutside(dir, allowedRoot) {
    for entry : fs.walk(dir) {
        triple = entry
        dirPath = triple[0]
        dirs = triple[1]
        files = triple[2]
        for d : dirs {
            if d == ".alc" && dirPath.find(allowedRoot) != 0 {
                return false
            }
        }
        for f : files {
            if f.find(".alc") >= 0 && dirPath.find(allowedRoot) != 0 {
                return false
            }
        }
    }
    return true
}

function RunWithEnv(envName, envValue, cmd) {
    if envName != "" {
        os.setEnv(envName, envValue)
    }
    out = os.popen(cmd + " 2>&1")
    if envName != "" {
        os.unsetEnv(envName)
    }
    return out
}

function AssertReport(out) {
    start = out.find("REPORT:")
    assert(start >= 0, "the packed app did not print its report: " + out)
    return out
}

function Main() {
    bin = sys.executable
    scratch = os.mkTmpDir()
    buildDir = scratch + "/build"
    fs.mkDir(buildDir)
    appSource = buildDir + "/packed_entry_app.al"
    artifact = scratch + "/packed_entry_app"
    # fs.walk yields symlink-resolved paths (/private/var/... on macOS while
    # the temp API hands out /var/...), so the hygiene comparison anchors on
    # the resolved build dir.
    buildDir = fs.realpath(buildDir)

    fs.writeFile(appSource, "import os\nimport fs\nimport sys\n\ntarget = sys.argv[1]\nreport = \"REPORT:\"\nhadTag = false\nhadDir = false\ntry {\n    hadTag = os.getEnv(\"AL_APP_TAG\", \"\") != \"\"\n} catch e {\n    hadTag = false\n}\ntry {\n    hadDir = os.getEnv(\"AL_APP_DIR\", \"\") != \"\"\n} catch e {\n    hadDir = false\n}\nif hadTag {\n    report += \"TAG-OK;\"\n} else {\n    report += \"TAG-MISSING;\"\n}\nif hadDir {\n    report += \"DIR-OK;\"\n} else {\n    report += \"DIR-MISSING;\"\n}\nif sys.argv.len == 2 {\n    report += \"ARGS-OK;\"\n} else {\n    report += \"ARGS-BAD;\"\n}\nthrew = false\ntry {\n    fs.writeFile(target, \"entry\")\n} catch e {\n    threw = true\n}\nif threw {\n    report += \"WRITE-DENIED\"\n} else {\n    report += \"WRITE-OK\"\n}\nprint(report)\n")

    # Packing compiles the entry script like any source build; its compile
    # cache belongs to the build directory.
    packOut = RunWithEnv("", "", "\"" + bin + "\" -o \"" + artifact + "\" --app-tag alpackentry --pack \"" + appSource + "\"")
    assert(fs.exists(artifact), "packing produced no artifact: " + packOut)

    targetA = scratch + "/target_a.txt"
    outA = AssertReport(RunWithEnv("", "", "\"" + artifact + "\" \"" + targetA + "\""))
    assert(outA.find("TAG-OK") >= 0, "deployment tag env missing: " + outA)
    assert(outA.find("DIR-OK") >= 0, "deployment dir env missing: " + outA)
    assert(outA.find("ARGS-OK") >= 0, "argument forwarding broken: " + outA)
    assert(outA.find("WRITE-OK") >= 0, "ungated packed write must succeed: " + outA)

    targetB = scratch + "/target_b.txt"
    outB = AssertReport(RunWithEnv("AL_OPTIONS", "--permission", "\"" + artifact + "\" \"" + targetB + "\""))
    assert(outB.find("WRITE-OK") >= 0, "packed app must ignore AL_OPTIONS: " + outB)

    # The inherited policy channel is read-only for a run, so the C/E
    # comparisons go through a governed parent fixture: that run publishes
    # its own channel, and its child receives it. A nested source run and
    # the packed app are both gated by the inherited baseline, and the
    # packed app reports the pick-up on stderr for the host to confirm.
    fixture = path.dirName(sys.argv[0]) + "/pack_entry_governed_parent.al"

    # A governed run withholds HOME from its children, so the packed app
    # started by the fixture cannot locate the platform cache directory and
    # would extract its payload under the working directory. The branch
    # grants the cache root variable instead and points it at a scratch
    # directory, which is removed with the rest.
    sfxRoot = os.mkTmpDir()
    os.setEnv("AL_SFX_CACHE_DIR", sfxRoot)
    targetC = scratch + "/target_c.txt"
    outC = AssertReport(RunWithEnv("", "", "\"" + bin + "\" --permission --allow-run --allow-env=AL_SFX_CACHE_DIR \"" + fixture + "\" \"" + artifact + "\" \"" + targetC + "\""))
    os.unsetEnv("AL_SFX_CACHE_DIR")
    assert(outC.find("WRITE-DENIED") >= 0, "packed app must apply the inherited policy baseline: " + outC)
    assert(outC.find("Picked up AL_INHERITED_OPTIONS=") >= 0, "packed app must report the inherited policy on stderr: " + outC)

    assert(NoAlcOutside(scratch, buildDir), "a packed run must not write bytecode cache anywhere in the workspace")

    targetD = scratch + "/target_d.txt"
    outD = AssertReport(RunWithEnv("AL_OPTIONS", "--permission", "\"" + bin + "\" \"" + appSource + "\" \"" + targetD + "\""))
    assert(outD.find("WRITE-DENIED") >= 0, "AL_OPTIONS must gate a source run: " + outD)

    targetE = scratch + "/target_e.txt"
    outE = AssertReport(RunWithEnv("", "", "\"" + bin + "\" --permission --allow-run \"" + fixture + "\" \"" + bin + "\" \"" + appSource + "\" \"" + targetE + "\""))
    assert(outE.find("WRITE-DENIED") >= 0, "the inherited policy channel must gate a nested source run: " + outE)

    assert(NoAlcOutside(scratch, buildDir), "the source-run comparisons must not write bytecode cache outside the build dir")

    rc = os.system("\"" + artifact + "\" --uninstall > /dev/null 2>&1")
    assert(rc == 0, "the packed uninstall action must stay idempotent")
    fs.removeTree(sfxRoot)
    fs.removeTree(scratch)
    print("PASS pack entry policy")
}

if sys.platform == "windows" {
    print("SKIP pack entry policy on Windows")
} else {
    Main()
}
