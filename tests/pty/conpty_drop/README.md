# Zero-ALang ConPTY input-loss control (issue_134)

The Windows ConPTY residual input drop (issue_134) is attributed to the
conhost input pipe, upstream of the ALang runtime and the pty module. This
directory hosts the zero-ALang control child that pinned that attribution:
a Win32 C program mirroring `tests/pty/app_repaint.al` byte-for-byte (same
raw console mode, same two WriteFile calls per 20ms frame, same
WaitForSingleObject + single-shot ReadFile read pattern as the runtime's
VT input path).

## Why a C child

The whole point of the control is that NO ALang code participates: if the
native child loses injected keys under the same repaint storm, the loss is
upstream of ALang and there is no in-tree fix surface. This is a deliberate
exception to the test-helpers-are-ALang rule; the driver driving it stays
ALang (`tests/pty/test_pty_conpty_repaint_key_delivery.al`).

## Build (Windows host, MSVC)

```
tests\pty\conpty_drop\build_native.bat
```

## Run

Point the repaint guard's `AL_PROBE_CHILD` at the built exe instead of the
ALang fixture:

```
set AL_PROBE_CHILD=tests\pty\conpty_drop\native_child.exe
output\bin\al tests\pty\test_pty_conpty_repaint_key_delivery.al
```

Modes:

- default: VT-input ReadFile path (the runtime's raw shape);
- `AL_NATIVE_CHILD_MODE=rec`: record-mode reader (ReadConsoleInput) -
  answers whether a lost key ever becomes a console record at all;
- `AL_PROBE_ONEWRITE=1`: single-write-per-frame mitigation probe
  (~6x loss reduction, cannot close it).

Reference verdicts (2026-10-07, idle host): repaint child ~25% key loss;
native VT ReadFile 2/16 lost, record-read 3/16 lost, burst 3/8 lost - the
same shape as the ALang fixture, proving the drop sits inside conhost.
