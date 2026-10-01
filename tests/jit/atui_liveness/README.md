# ATUI app liveness probes (FreeAccess hand-over follow-up)

Validates that an ATUI application stays responsive on the current runtime:
boot, idle, and interaction must all produce observable reactions. These
probes are the corrected form of the 2026-09-30 FreeAccess hand-over case
(`frame-loop starvation + GC safepoint SIGSEGV`), whose original
output-growth probes misread a healthy app as frozen.

## Verdict of the hand-over investigation (2026-10-01)

The reported phenomena were re-examined on the current build; none
reproduces as a runtime defect:

1. **"Zero-interaction idle freeze in ~2s (3/3)"** - measurement artifact.
   An idle file-manager UI has nothing to redraw, so *no output growth* is
   the healthy state. Injection of keys after the declared freeze gets
   normal rendered responses (probe_idle_response.al asserts this).
2. **"Interactive frozen=true (~95% main-thread CPU)"** - flow-control
   artifact. The pty output buffer backs up while the driver sleeps
   between reads; the response is queued, not lost. Reading for another
   ~1s delivers it (12 KB in the three patient-driver runs).
3. **"vm:debug log stops growing when the core pins"** - the per-instruction
   log flood itself saturates a core (snprintf + fwrite + localtime per
   instruction) and the log ROTATES (rename), so a watched tail goes quiet
   while the rotated file keeps growing. Never run vm:debug during a
   liveness measurement.
4. **Two SIGSEGV dumps in GcCollector::DrainMarkStack** (from
   MnEnterSafepointIfRequested <- RunCoroUntilDone <- Run) were captured on
   the downstream's own ALang checkout, which predates the GC fix batch.
   The same crash shape (coro cancel + frame death + shared-instance
   closures) is tests/gc/test_gc_coro_cancel_frame_churn.al: 8/8 clean on
   the current build (fixes 3dc4f44b + 59036c70), and the cancel-churn
   safepoint samples clean under the probes.

See reviews/issues/ for the filed investigation record.

## Correct liveness criterion

**Response to input, never output growth.** A pty is flow-controlled: the
app renders at the reader's pace, so "output stopped" happens for healthy
apps whenever the reader pauses. Both probes below inject keys and assert
that rendered bytes arrive within a bounded window.

## Prerequisites

- FreeAccess checkout (default `/Users/zqh/repo/freeaccess`, override with
  `FA_APP_DIR`), with `tests/e2e/fixtures/pix.png` present.
- ATUI checkout as a sibling of the ALang repo (`~/repo/atui`): the probes
  import the harness with a file-relative path (`../../../../atui/...`)
  that resolves against `~/repo/atui`, matching FreeAccess's own layout.
- `AL_BIN` pointing at the ALang binary under test (the harness defaults to
  `~/repo/alang`, which may be a different checkout - set it explicitly).
- Run from any directory; the probes set `AL_MODULE_PATH`/`AL_PATH` for the
  child themselves.

## Files

- `probe_idle_response.al` - boots the app, waits for the output to go
  quiet, then asserts the app still renders in response to keys.
- `probe_interactive.al` - drives a navigation + click sequence and
  asserts a rendered response after each step.

Both are manual probes (not suite members: the runner only picks up
`test_*.al` files directly inside a category directory).
