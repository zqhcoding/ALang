#!al
# Guard: a packed app opens no structured event channel. The packed-app
# argument contract bypasses interpreter option parsing, so the event
# descriptor stays unset and the runtime writes no JSON Lines events. A
# regression left the descriptor at descriptor 0: for an app launched from a
# terminal, descriptor 0 is the terminal, and the policy_effective,
# process_spawn and process_exit lines flashed over the app's own output.
# The test packs a probe app that spawns one child and prints a marker, runs
# the artifact with descriptor 0 connected read-write to a file, and asserts
# the file stays empty while the marker reaches stdout. On Windows
# descriptor 0 is not writable, so the file assertion carries no signal
# there and only the stdout cleanliness is checked.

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
    appSource = buildDir + "/event_sink_app.al"
    artifact = scratch + "/event_sink_app"
    # One child spawn: under the regression it emits a process_spawn and a
    # process_exit event pair on the event channel.
    fs.writeFile(appSource, "import os\ns = os.popen(\"echo probe\")\nprint(\"MARKER \" + s.trim())\n")

    packOut = Run("\"" + bin + "\" -o \"" + artifact + "\" --app-tag eventfd --pack \"" + appSource + "\"")
    packed = artifact + (sys.platform == "windows" ? ".exe" : "")
    assert(fs.exists(packed), "packing the probe app produced no artifact: " + packOut)

    fd0 = scratch + "/fd0.txt"
    fs.writeFile(fd0, "")
    redirect = sys.platform == "windows" ? "< \"" + fd0 + "\"" : "0<> \"" + fd0 + "\""
    out = Run("\"" + packed + "\" " + redirect)
    assert(out.contains("MARKER"), "the packed app did not reach its marker: " + out)
    assert(!out.contains("schemaVersion"), "structured events reached the app's stdout: " + out)
    if sys.platform != "windows" {
        fd0Content = fs.readFile(fd0)
        assert(fd0Content.trim() == "", "structured events reached descriptor 0: " + fd0Content)
    }

    fs.removeTree(scratch)
    print("PASS packed app event sink")
}

Main()
