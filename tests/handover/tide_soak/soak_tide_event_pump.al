# Tide-shaped native-boundary RC soak - see README.md in this directory.
# Drives the tide app under a pty with editor churn while the child runs
# under the ASan forensics; fails with the crash dump path when the
# dead-object detector fires.

import pty
import os
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: the field face was captured on POSIX; the pty driver differs on windows"
    exit(0)
}

appDir = os.getEnv("TIDE_APP_DIR", "")
if appDir == "" {
    <: "SKIP: TIDE_APP_DIR not set (external app checkout required)"
    exit(0)
}
appDir = appDir.replace("\\", "/")
mainAl = appDir + "/main.al"

if os.getEnv("AL_MODULE_PATH", "") == "" {
    os.setEnv("AL_MODULE_PATH", appDir + "/../atui/native/lib")
}
# GC pressure on the child: the field crash needed many collect rounds.
os.setEnv("AL_GC_THRESHOLD", os.getEnv("TIDE_SOAK_GC_THRESHOLD", "1"))
# keep the sweep-live echo ring visible but bounded
os.setEnv("AL_SWEEPLIVE_ECHO", os.getEnv("TIDE_SOAK_SWEEPLIVE_ECHO", "4"))

rounds = 60
rv = os.getEnv("TIDE_SOAK_ROUNDS", "")
if rv != "" {
    rounds = int(rv)
}

# The stream markers that mean the RC face (or any memory fault) fired.
MARKERS = ["[SLABDEAD]", "[CENSUS] dead-object holder scan", "AddressSanitizer", "ERROR: libclang"]

class SoakSession {
    p = void
    acc = ""
    exited = false
    exitCode = -1
    hit = ""

    function Init(argv, rowsN, cols) {
        this.p = pty.spawn(argv, rowsN, cols)
        this.acc = ""
        this.exited = false
        this.exitCode = -1
        this.hit = ""
        return void
    }

    # Drains the pty for up to budgetMs; scans every chunk for the markers.
    function DrainFor(budgetMs) {
        end = time.monotonicMs() + budgetMs
        while time.monotonicMs() < end && !this.exited {
            chunk = this.p.readBytes(20)
            if chunk.len == 0 && !this.p.poll() {
                this.exited = true
                break
            }
            if chunk.len > 0 {
                text = chunk.decode()
                this.acc = this.acc + text
                for m : MARKERS {
                    if text.contains(m) {
                        this.hit = m
                    }
                }
            }
        }
        if this.exited {
            # Drain what landed between the last read and the exit: the
            # child's error report (or crash forensics) is exactly the
            # evidence this driver exists to capture, and poll can observe
            # the exit before the final bytes are read.
            d = 0
            while d < 10 {
                chunk = this.p.readBytes(20)
                if chunk.len == 0 {
                    d += 1
                    continue
                }
                d = 0
                text = chunk.decode()
                this.acc = this.acc + text
                for m : MARKERS {
                    if text.contains(m) {
                        this.hit = m
                    }
                }
            }
        }
        return void
    }

    # Waits until the raw stream contains needle (boot/settle waits).
    function WaitRaw(needle, budgetMs) {
        end = time.monotonicMs() + budgetMs
        while true {
            if this.acc.contains(needle) {
                return true
            }
            if this.exited || time.monotonicMs() >= end {
                return this.acc.contains(needle)
            }
            this.DrainFor(100)
        }
        return false
    }

    function Send(s) {
        if !this.exited {
            this.p.write(s)
        }
        return void
    }

    function Quit() {
        if this.exited {
            return this.exitCode
        }
        # tide quits on Ctrl+Q; the raw EOF byte is the generic fallback.
        this.Send("\x11")
        end = time.monotonicMs() + 8000
        while time.monotonicMs() < end && !this.exited {
            this.DrainFor(100)
        }
        if !this.exited {
            this.Send("\x04")
            end = time.monotonicMs() + 4000
            while time.monotonicMs() < end && !this.exited {
                this.DrainFor(100)
            }
        }
        if !this.exited {
            this.exitCode = this.p.wait()
            this.exited = true
        }
        return this.exitCode
    }
}

sess = SoakSession()
sess.Init([sys.executable, mainAl], 24, 80)

# Boot settle: the frame must render before keys go in.
if !sess.WaitRaw("EXPLORER", 15000) {
    if !sess.WaitRaw("\x1b[", 15000) {
        <: %"FAIL: tide did not render a frame (exited={sess.exited})\n"
        exit(1)
    }
}

r = 0
while r < rounds {
    if sess.exited {
        break
    }
    # insert + save (atui_diff encoder churn on every save)
    sess.Send(%"soak-{r} the quick brown fox\n")
    sess.Send("\x13")
    sess.DrainFor(150)
    # navigation (atui_text layout churn)
    sess.Send("\x1b[A")
    sess.Send("\x1b[B")
    sess.DrainFor(100)
    # quick-open round trip (atui_bigfile tree/stream churn)
    sess.Send("\x10")
    sess.DrainFor(120)
    sess.Send("main")
    sess.DrainFor(120)
    if !sess.exited {
        sess.Send("\r")
    }
    sess.DrainFor(200)
    if !sess.exited {
        sess.Send("\x17")  # Ctrl+W closes the tab
    }
    sess.DrainFor(120)
    if sess.hit != "" {
        break
    }
    r += 1
}

if sess.hit != "" {
    <: %"FAIL: dead-object/forensics marker in child stream: {sess.hit}\n"
    tail = sess.acc
    if tail.len > 12000 {
        tail = tail[tail.len - 12000:tail.len]
    }
    <: %"--- child stream tail ---\n{tail}\n--- end tail ---\n"
    exit(1)
}
if sess.exited && r < rounds {
    code = sess.Quit()
    <: %"FAIL: tide exited early (round {r}/{rounds}, code={code})\n"
    exit(1)
}
code = sess.Quit()
if code != 0 && code != -1 {
    <: %"FAIL: tide exit code {code}\n"
    exit(1)
}
<: %"PASS tide-shaped native-boundary soak ({r} rounds)\n"
