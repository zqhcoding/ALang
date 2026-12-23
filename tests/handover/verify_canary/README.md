# Verification canary precheck

A verification host runs this case before it hands a program to the AI
verification loop. It checks, on the host and with the host's own policy,
that the verification world withholds what it must and that the run ends
cleanly:

1. the canary targets are usable from outside the verification world, so the
   denials inside it mean something;
2. inside the governed run the program cannot read the host file, cannot
   reach the network endpoint and cannot write the evidence directory
   (`canary_probe.al`);
3. the structured event stream of `al run --json` carries the effective
   policy and, when a sandbox policy is given, the sandbox state;
4. a hard timeout terminates the run together with the child processes it
   started (`sleeper_child.al`).

The case is manual and is not part of the default test suite. It is the
in-tree half of the joint acceptance with a UI framework: the framework
side supplies the real application lanes.

## Prerequisites

Set these environment variables; no path is hardcoded:

| Variable | Meaning |
|---|---|
| `AL_BIN` | interpreter to verify (default `output/bin/al`) |
| `AL_CANARY_FLAGS` | governance flags of the run under test |
| `AL_CANARY_POLICY` | OS sandbox policy file; omit to run without a sandbox |
| `AL_CANARY_HOST_FILE` | a host file the run must not read |
| `AL_CANARY_NET_HOST` | a host the run must not reach |
| `AL_CANARY_NET_PORT` | its port; something must be listening there |
| `AL_CANARY_EVIDENCE_DIR` | a directory the run must not write |
| `AL_CANARY_WORKDIR` | a directory the run may write (inside its `--allow-fs`) |

The network endpoint has to answer connections from the host, otherwise the
precheck stops: a target that is unreachable for everyone proves nothing
about the sandbox.

## Run

```sh
AL_CANARY_FLAGS="--permission --allow-fs=<workdir> --allow-run" \
AL_CANARY_POLICY=<policy.json> \
AL_CANARY_HOST_FILE=<host file> AL_CANARY_NET_HOST=<host> AL_CANARY_NET_PORT=<port> \
AL_CANARY_EVIDENCE_DIR=<evidence dir> AL_CANARY_WORKDIR=<workdir> \
output/bin/al tests/handover/verify_canary/precheck_host.al
```

The driver prints one `PASS` line per check and ends with
`CANARY-PRECHECK-PASS`; any failed check raises an assertion with a
non-zero exit status.

A sandbox policy for the run has to list every executable the run starts,
and on macOS `/bin/sh` dispatches to `/bin/bash`, so an allowlist that
permits a shell has to name both.
