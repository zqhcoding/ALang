# Tide-shaped native-boundary RC soak (handover case)

Drives the tide app (pure-ALang host of the atui native modules) under a pty
with scripted editor churn - text insert + save (atui_diff), navigation
(atui_text), quick-open round trips (atui_bigfile) - under GC pressure, and
watches the child stream for the dead-object bust / ASan report that the
field soak hit at 43 minutes. The driver lives in the alang tree (dogfooding
rule); it only READS the external checkouts.

## Prerequisites

- `TIDE_APP_DIR` - absolute path to the tide checkout (containing `main.al`).
  The sibling atui checkout supplies the native libraries
  (`TIDE_APP_DIR/../atui/native/lib`) unless `AL_MODULE_PATH` is set.
- The child interpreter is this binary (`sys.executable`), i.e. the ASan
  build - the forensics layer (dead-object detector, holder census) must be
  present for the detection to mean anything.

## Optional env

- `TIDE_SOAK_ROUNDS` (default 60) - editor churn rounds; one round is
  insert + save + navigate + quick-open/close.
- `TIDE_SOAK_GC_THRESHOLD` (default 1) - the child's AL_GC_THRESHOLD.
- `TIDE_SOAK_SWEEPLIVE_ECHO` (default 4) - child's AL_SWEEPLIVE_ECHO.

## Run

```
TIDE_APP_DIR=/path/to/tide timeout 2400 output/bin/al tests/handover/tide_soak/soak_tide_event_pump.al
```

On the dead-object bust the child prints `[SLABDEAD]` and the holder census
(`[CENSUS] ...`), exits 139, and the driver fails with the dump file path
from the stream. A clean run prints `PASS` after all rounds.
