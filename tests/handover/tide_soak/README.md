# Soak of the tide app's native boundary for the release candidate (handover case)

This drives the tide app (a pure-ALang host for the atui native modules) in a
pty (pseudo-terminal) with scripted editor churn: text insert and save
(atui_diff), navigation (atui_text), and quick-open round trips
(atui_bigfile). It runs under GC (garbage collection) pressure and watches
the child's output stream for the dead-object abort or AddressSanitizer
(ASan) report that an earlier field run of this soak (a long-duration
endurance test) hit at 43 minutes. The driver script lives in the alang
tree, following the dogfooding rule. It only reads the external checkouts.

## Prerequisites

- `TIDE_APP_DIR`: absolute path to the tide checkout, which must contain
  `main.al`. The native libraries come from the adjacent atui checkout
  (`TIDE_APP_DIR/../atui/native/lib`) unless `AL_MODULE_PATH` is set.
- The child interpreter is this binary (`sys.executable`), that is, the ASan
  build. The diagnostic layer (the dead-object detector and the holder
  census) must be present, otherwise the detection tells us nothing.

## Optional env

- `TIDE_SOAK_ROUNDS` (default 60): the number of editor churn rounds. One
  round is insert, save, navigate, and quick-open/close.
- `TIDE_SOAK_GC_THRESHOLD` (default 1): sets the child's AL_GC_THRESHOLD.
- `TIDE_SOAK_SWEEPLIVE_ECHO` (default 4): sets the child's AL_SWEEPLIVE_ECHO.

## Run

```
TIDE_APP_DIR=/path/to/tide timeout 2400 output/bin/al tests/handover/tide_soak/soak_tide_event_pump.al
```

When the dead-object detector fires, the child prints `[SLABDEAD]` and the
holder census (`[CENSUS] ...`), exits with code 139, and the driver fails
and reports the dump file path it saw in the stream. A clean run prints
`PASS` after all rounds.
