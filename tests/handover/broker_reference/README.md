# Reference permission broker

A verification host can let an external policy broker judge the calls a run
makes. The interpreter connects to it with `--permission-broker=<socket path>`
and asks it about every call the static capability policy allows; the wire
protocol is specified in SPEC 20.12 ("Permission broker wire protocol").
`broker_reference.cc` is a complete minimal peer for that protocol on POSIX:

- it accepts the policy handshake and echoes the policy digest;
- it answers each decision request from a command-line rule list
  (`--deny <capability> <resource>`, `*` matches any value) and allows
  everything else;
- it logs every request to stderr as one JSON object per line;
- it exits by itself after `--max-connections` connections have closed.

The broker speaks the POSIX transport (a Unix domain stream socket). The
Windows transport is a named pipe and is covered by the client unit test
`tests/ut/permission_broker` only.

## Why this helper is C++

ALang has no Unix domain socket interface, so the broker peer cannot be
written in ALang. This is the one handover asset in this directory that uses
another language; the demo driver below is written in ALang.

## Build

From the repository root:

```sh
c++ -std=c++17 -O2 -o build/broker_reference tests/handover/broker_reference/broker_reference.cc
```

## Run the demo

```sh
BROKER_REF_BIN=build/broker_reference output/bin/al tests/handover/broker_reference/run_demo.al
```

The driver starts the broker with a deny rule for one target, runs the same
gated write twice and prints `PASS broker reference demo` when the allowed
write goes through and the denied one raises `CapabilityError`. The case is
manual: it is not part of the default test suite.
