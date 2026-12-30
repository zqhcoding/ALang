# Mouse input spin (host-app soak)

Reproduction driver for the event loop losing its idle park after one SGR
mouse event (`reviews/issues/issue_177_eventloop_input_wake_spin_20261010.md`).
The driver is a handover asset: it needs a host app that reads the terminal
and is never part of the default suite.

## Run

From the host app checkout with its ALang and UI dependency checkouts
deployed as siblings:

```bash
AL_BIN=<alang>/output/bin/al AL_MODULE_PATH=<ui>/native/lib FA_START_DIR=$PWD \
  /usr/bin/time -l "$AL_BIN" <alang>/tests/handover/mouse_input_spin/repro.al
```

## Prerequisites

- `AL_BIN`: the interpreter to run the app with (defaults to
  `output/bin/al`).
- `AL_APP`: the host app entry file (defaults to `main.al`), resolved in the
  working directory.
- `AL_MODULE_PATH`: the native module directory of the UI dependency.

## What to watch

The driver spawns the app on a pty, idles three seconds, sends one SGR
mouse click (press and release), idles 30 seconds, writes `q` and waits
five seconds.

- Healthy: the process user time stays under 0.5 seconds over the idle
  window and the driver prints `still-alive: false`.
- Defect: the first click flips the app to a sustained 80 to 100 percent CPU
  spin, the user time exceeds 10 seconds and the driver prints
  `still-alive: true`.

Removing the two mouse-write lines keeps the CPU at baseline, which
isolates the trigger to the mouse event.
