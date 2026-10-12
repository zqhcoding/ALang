#!al
# FA pty soak driver v3: input-only pty, file-redirected output, rate-limited
# flood, and a wedge probe - when the pty input backlog stops draining we stop
# writing, probe with a navigation key, and measure whether FA resumes
# consuming input (capture-file growth). A persistent stall is itself a
# finding: FA's stdin pipeline stopped consuming while alive.

import pty
import time
import fs
import os

# Parameterized by env so the same driver runs on macOS and Windows hosts:
#   AL_SOAK_FA_DIR   FA checkout dir containing main.al (default: sibling of cwd)
#   AL_SOAK_LIB_DIR  atui native lib dir        (default: sibling atui checkout)
#   AL_SOAK_AL       interpreter path           (default: cwd-relative output/bin/al)
#   AL_SOAK_ROUNDS   flood rounds               (default 15; ASan sessions are slow)
CWD = os.getCwd()
onWindows = os.uname()["sysname"] == "Windows"
AL = os.getEnv("AL_SOAK_AL", CWD + "/output/bin/al")
FADIR = os.getEnv("AL_SOAK_FA_DIR", CWD + "/../freeaccess")
LIBP = os.getEnv("AL_SOAK_LIB_DIR", CWD + "/../atui/native/lib")
CAP = "/tmp/fa_cap.log"
if onWindows {
    # No POSIX /tmp here: keep the capture inside the checkout (hidden temp
    # name covered by the .gitignore hidden-file rule), resolve the .exe
    # suffix, and launch through cmd. The FA child compiles its imports from
    # scratch on a cold .alc cache and native modules resolve through
    # AL_MODULE_PATH at compile time, so the FA checkout's documented run
    # prerequisite is injected into the inherited environment.
    AL = os.getEnv("AL_SOAK_AL", CWD + "/output/bin/al.exe")
    CAP = CWD + "/.tmp_fa_cap.log"
    os.setEnv("AL_MODULE_PATH", LIBP)
}
ROUNDS = int(os.getEnv("AL_SOAK_ROUNDS", "15"))

fs.writeFile(CAP, "")

if onWindows {
    # cmd's parser is picky about forward-slash program paths and redirect
    # targets - hand it backslash forms for everything after /c.
    cmdLine = "cd /d " + FADIR.replace("/", "\\") + " && " + AL.replace("/", "\\") +
        " main.al > " + CAP.replace("/", "\\") + " 2>&1"
    p = pty.spawn(["cmd", "/c", cmdLine], 40, 120)
} else {
    p = pty.spawn(["/bin/sh", "-c", "cd " + FADIR + " && AL_MODULE_PATH=" + LIBP + " " + AL + " main.al > " + CAP + " 2>&1; echo FA_RC=$? >> " + CAP], 40, 120)
}

time.sleep(2.5)
if !p.poll() {
    print("FA exited during boot\n")
    print(fs.readFile(CAP))
    assert(false, "FA boot failure")
}

capSize = fs.stat(CAP)["size"]

# ---- flood -------------------------------------------------------------------
r = 0
wedged = false
while r < ROUNDS && !wedged {
    if !p.poll() {
        print("FA exited early at round " + str(r) + "\n")
        break
    }
    batch = ""
    y = 3
    while y < 21 {
        x = 3
        while x < 22 {
            batch = batch + %"\x1b[<35;{x};{y}M"
            x += 6
        }
        x = 32
        while x < 116 {
            batch = batch + %"\x1b[<35;{x};{y}M"
            x += 16
        }
        y += 3
    }
    if r % 3 == 2 {
        cy = 3 + (r % 16)
        batch = batch + %"\x1b[<0;6;{cy}M" + %"\x1b[<0;6;{cy}m"
    }
    batch = batch + %"\x1b[<64;40;{5 + r % 8}M"

    i = 0
    while i < batch.len {
        n = 256
        if batch.len - i < n {
            n = batch.len - i
        }
        p.write(batch[i:i + n])
        i += n
    }

    # wedge probe every 10 rounds: pause, then opposite navigation keys - at
    # least one of them moves the selection from any interior row, so a live
    # FA must repaint (capture grows). A frozen capture alone does not prove
    # a stall: an edge selection diffs to a zero-byte repaint, and liveness
    # must be asserted as a response to input, never as raw output growth.
    # So a still-frozen capture is disambiguated with the quit key: a live
    # pipeline exits the app cleanly, a dead one stays past the grace window.
    if r % 10 == 9 {
        time.sleep(5.0)
        before = fs.stat(CAP)["size"]
        p.write("\x1b[B")   # Down arrow: cursor move -> repaint
        time.sleep(2.0)
        p.write("\x1b[A")   # Up arrow: reverses the move unless 1-row list
        time.sleep(3.0)
        after = fs.stat(CAP)["size"]
        if after == before {
            p.write("q")
            time.sleep(3.0)
            if p.poll() {
                wedged = true
                print("WEDGE: FA stopped consuming input after round " + str(r) + " (capture frozen at " + str(before) + " bytes, quit key unanswered)\n")
                break
            }
            print("NOTE: capture frozen after the navigation keys but the quit key exited the app - zero-byte repaint, input pipeline alive\n")
            break
        }
    }
    time.sleep(0.05)
    r += 1
}

# ---- shutdown ------------------------------------------------------------------
time.sleep(0.5)
p.write("q")
time.sleep(2.0)
if p.poll() {
    p.write("\r")
    time.sleep(1.0)
}
if p.poll() {
    p.kill()
}
p.wait()

cap = fs.readFile(CAP)

bust = cap.find("[SLABCANARY]")
if bust < 0 {
    bust = cap.find("[SLABCHAIN]")
}
if bust < 0 {
    bust = cap.find("[SLABBAD]")
}
if bust < 0 {
    bust = cap.find("AddressSanitizer")
}
if bust < 0 {
    bust = cap.find("Watchdog: Hang")
}
assert(bust < 0, %"corruption bust in FA session, see " + CAP)
assert(!wedged, "FA input pipeline stalled - see " + CAP)

print("PASS fa pty soak v3: " + str(r) + "/" + str(ROUNDS) + " rounds, capture " + str(cap.len) + " bytes\n")
