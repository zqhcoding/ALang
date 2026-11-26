# Control experiment for ConPTY input loss with no ALang code (issue_134)

The remaining input loss on Windows ConPTY (issue_134) comes from the conhost
input pipe. That is upstream of the ALang runtime and of the pty (pseudo-terminal)
module. This directory contains the control child process that established that
conclusion, and it runs no ALang code. It is a Win32 C program that reproduces
`tests/pty/app_repaint.al` byte-for-byte: the same raw console mode, the same
two WriteFile calls per 20ms frame, and the same read pattern as the runtime's
VT input path (a WaitForSingleObject wait followed by one ReadFile call).

## Why the child is written in C

The point of the control experiment is that no ALang code takes part. If the
native child loses injected keys under the same rapid repaint load, the loss
happens upstream of ALang and there is nothing to fix inside this repository.
This is a deliberate exception to the rule that test helpers are written in
ALang. The driver that runs the child stays in ALang:
`tests/pty/test_pty_conpty_repaint_key_delivery.al`.

## Build (Windows host, MSVC)

```
tests\pty\conpty_drop\build_native.bat
```

## Run

Set the repaint guard's `AL_PROBE_CHILD` to the built exe instead of the
ALang fixture:

```
set AL_PROBE_CHILD=tests\pty\conpty_drop\native_child.exe
output\bin\al tests\pty\test_pty_conpty_repaint_key_delivery.al
```

Modes:

- default: the VT-input ReadFile path, the same shape the runtime uses;
- `AL_NATIVE_CHILD_MODE=rec`: the record-mode reader (ReadConsoleInput),
  to answer whether a lost key ever becomes a console record at all;
- `AL_PROBE_ONEWRITE=1`: write once per frame instead of twice, as a
  mitigation probe. It gives a ~6x loss reduction but does not eliminate the loss.

Reference results (2026-10-07, idle host): the repaint child loses ~25% of
keys; the native VT ReadFile mode lost 2/16 keys, the record-read mode lost
3/16 keys, and the burst test lost 3/8 keys. This is the same shape as the
ALang fixture, which shows the drop happens inside conhost.
