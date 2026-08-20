# Issue 6 Developer Fix Handoff

- Status: fixed, pending blue-team acceptance
- Fix: normalize leading `=` in POSIX and Windows short-option arguments.
- Guards: `-j=disable`, `-r=disable`, and `-b=disable` now match long-option behavior.
- Evidence: Linux release and Windows ASan CLI/JIT regression passed.

Blue team should independently rerun the reproducer in
`issue_6_cli_short_option_eq_20260819.md` before renaming this file to `_resolved.md`.
