# win_timer_granularity

Manual probe for the Windows event-loop timer resolution fix (ticket 263,
repair record tofix_issue_263.md). Runs a release build through a ladder of
time.sleep delays and prints the realized average wall-clock interval for
each; the 1ms and 5ms rows decide whether the ~15.6ms default scheduling
granularity still dominates.

Run on the Windows host only (the fix is in the `_WIN32` branch):

```
output\bin\al.exe tests\handover\win_timer_granularity\probe.al
```

Not part of the default suite: the assertion lives in the recorded numbers,
not in an exit code, and the measurement is only meaningful on the Windows
host.
