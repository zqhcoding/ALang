# 100 — [vm/io] pipe frame written from a coroutine inside the App kernel: child reads the full frame, replies, then dies; same frame from a bare parent survives

- **category**: vm / io (os.spawn pipe + co-write interplay under the App kernel)
- **risk**: high (blocks any child-process protocol larger than ~450 bytes per frame; observed killing an LSP session)
- **date**: 2026-11-04
- **status**: open

## Observed behavior (measured)

Context: a fullscreen App-kernel program (the TIDE editor) spawns a child
(`al mock_lsp_server.al`, an LSP-over-stdio echo server) through `os.spawn`
and writes JSON-RPC frames via `co { handle.write(frame) }`.

- Initialize frame of **473 bytes** (single write, one chunk): the child's
  `readRaw` accumulation observes `request=473 got=473` in one chunk, parses
  it, prints the 236-byte reply — and the child process **exits immediately
  after the reply** (parent transport observes EOF + `exited()`, i.e. an
  unexpected child exit; the frame content parsed fine on the child).
- The identical flow with a **410-byte** initialize frame (same handler, same
  reply size): child stays alive, session proceeds normally.
- The identical 473-byte flow driven from a **bare parent program** (no App
  kernel; main thread `handle.write` and also a `co { handle.write }`):
  child survives and answers.

So the trigger is the App-kernel execution context plus a larger single
frame; the frame bytes themselves arrive complete on the child.

| parent context | frame bytes | child outcome |
|---|---|---|
| bare `al` script | 473 | alive, replies |
| bare `al` script (co-write) | 456 | alive, replies |
| App-kernel program | ~410 | alive, replies |
| App-kernel program | 473 | **dies right after replying** |

## Impact

Any child-process JSON/line protocol whose request frames exceed ~450 bytes
hangs or loses its child when driven from an App-kernel host (LSP
initialize with real client capabilities is the first realistic casualty;
observed while wiring a production LSP client). The current downstream
workaround is a smaller initialize frame, which caps the advertised
capability surface.

## Root-cause direction

Suspects, in order: (1) the App kernel's coroutine pump interacting with the
co-write path (pipe-full yield never resumed, or a second queued write
clobbering the first); (2) the child-side `readRaw`/stdin buffer accounting
after a large single read when the parent is kernel-driven; (3) GC sweep
live-echo interference with the child's stdout pipe. The child's own log
shows a complete single-chunk read and a completed reply, so the child-side
parse path is clean; instrument the parent-side write sequence next
(per-write byte ranges and ordering) under the kernel.

## Reproduction

1. Child: an LSP-style echo server reading `Content-Length` framed requests
   from stdin and replying on stdout (the downstream repo's
   `tests/e2e/mock_lsp_server.al` reproduces as-is; its `readRaw`
   accumulation loop logs `request/got` byte counts).
2. Parent: an App-kernel program (`App().Init` + `Run`) that spawns the
   child, sends a `Content-Length: 473` framed initialize request through
   `co { handle.write }`, and polls `handle.exited()` — the child exits
   right after its reply. Swap the frame for a ~410-byte equivalent and the
   child survives. The same two frames from a bare parent script both
   survive.

Measured on the macOS build host with the deployed binary (build 2026-11-04
11:50, which includes the 2026-11-03/04 logging and build fixes).
