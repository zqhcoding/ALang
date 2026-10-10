#!al
# FA premature-free scene driver (issue #141 field scene 3). The slab
# premature-free writer that #141 hunts reproduces inside the FreeAccess
# e2e smoke workload at high frequency, on BOTH sides of the #164 fix:
#
#   - pre-fix binary (2026-10-10): 4 smoke rounds -> 2 SIGSEGV (one with
#     the canary guard capturing the writer fingerprint: Free() called with
#     the poison constant 0x5AFEC0DEBAADF00D read out of a freed
#     shared-freelist slot), 1 silent data corruption round, 1 clean round;
#   - fixed tree (includes 84ae3685 capture-cell): 3 smoke rounds -> 1
#     controlled bust with a NEW fingerprint (a byte-shifted real pointer
#     written into a cache-resident bucket-4 node's linkage:
#     0x00000b3406e810 << 8), 3 rounds with batch smoke-check failures
#     (silent corruption) -> independent writer, #141 stays open.
#
# The synthetic VM-level soaks (this directory's fa_pty_soak.al and the
# earlier event-bus soak) stay green on the same trees - the scene needs
# the FA host: its navigation/rescan/editor workload plus the ATUI native
# modules. AL_SLAB_TRAP is intentionally NOT set: the trap converts this
# scene into a boot-time SIGBUS (issue #168) that masks the free-site
# fingerprint.
#
# The driver runs the FA e2e smoke suite N rounds under the integrity
# guards and FAILS when a round dies by signal or leaves a crash dump in
# the dump directory (reproduction = guard failure; once the writer is
# fixed the driver goes quiet). A smoke round that merely fails checks
# without a crash is reported as a corruption suspect but not asserted -
# unrelated smoke flakes must not fail this driver.
#
# Prerequisites (env-var paths, never hardcoded): FA and atui sibling
# checkouts of the repo layout, FA at the amplifying revision
# (freeaccess 631fca5 or later - the editor-selection/status workload).
#
#   AL_SOAK_FA_DIR     FA checkout dir containing tests/e2e/smoke.al
#                      (default: sibling of cwd)
#   AL_SOAK_LIB_DIR    atui native lib dir      (default: sibling atui checkout)
#   AL_SOAK_AL         interpreter path         (default: cwd-relative output/bin/al)
#   AL_SCENE_ROUNDS    smoke rounds             (default 4; ~3 min per round)
#   AL_SCENE_DUMP_DIR  crash dump directory     (default: /tmp/fa_scene_dumps)

import fs
import os

CWD = os.getCwd()
AL = os.getEnv("AL_SOAK_AL", CWD + "/output/bin/al")
FADIR = os.getEnv("AL_SOAK_FA_DIR", CWD + "/../freeaccess")
LIBP = os.getEnv("AL_SOAK_LIB_DIR", CWD + "/../atui/native/lib")
SMOKE = FADIR + "/tests/e2e/smoke.al"
ROUNDS = int(os.getEnv("AL_SCENE_ROUNDS", "4"))
DUMPS = os.getEnv("AL_SCENE_DUMP_DIR", "/tmp/fa_scene_dumps")

if !fs.exists(SMOKE) {
    <: "FAIL: FA smoke not found at " + SMOKE + " (set AL_SOAK_FA_DIR)\n"
    exit(1)
}
fs.mkDir(DUMPS, true, false)

function Quote(p) {
    return "'" + p.replace("'", "'\\''") + "'"
}

function DumpCount() {
    n = 0
    for f : fs.listDir(DUMPS) {
        if f.find("al_crash_") == 0 {
            n += 1
        }
    }
    return n
}

# One smoke round: run under the same guard set the field evidence was
# captured with (shared-freelist walk + default canary + pop-time checks;
# the trap mode is NOT set - it converts the premature frees into an early
# page protection and masks the free-site fingerprint).
function RunRound(i) {
    out = "/tmp/fa_scene_round" + str(i) + ".txt"
    cmd = "cd " + Quote(FADIR) + " && AL_MODULE_PATH=" + Quote(LIBP) +
        " AL_CRASH_DUMP_DIR=" + Quote(DUMPS) +
        " AL_VM_WATCHDOG=off AL_SLAB_VERIFY=2 TERM=xterm-256color" +
        " " + Quote(AL) + " tests/e2e/smoke.al > " + Quote(out) + " 2>&1"
    before = DumpCount()
    rc = os.system(cmd)
    after = DumpCount()
    return {"rc": rc, "dumps": after - before, "out": out}
}

reproduced = false
i = 1
while i <= ROUNDS {
    r = RunRound(i)
    line = %"round {i}: rc={r["rc"]} newDumps={r["dumps"]}"
    <: line + "\n"
    if r["rc"] >= 128 {
        <: "FAIL: round " + str(i) + " died by signal (rc=" + str(r["rc"]) + ")\n"
        reproduced = true
    }
    if r["dumps"] > 0 {
        <: "FAIL: round " + str(i) + " produced crash dump(s) in " + DUMPS + "\n"
        reproduced = true
    }
    if r["rc"] == 1 {
        <: "note: round " + str(i) + " failed smoke checks with no crash - " +
            "possible silent data corruption, inspect " + r["out"] + "\n"
    }
    i += 1
}

if reproduced {
    <: "FAIL: premature-free scene reproduced (" + str(ROUNDS) + " rounds)\n"
    exit(1)
}
<: "PASS fa_premature_free_scene: " + str(ROUNDS) + " rounds, no crash signal, no dumps\n"
