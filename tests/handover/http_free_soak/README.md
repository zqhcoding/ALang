# http free soak (issue 481)

Connection-failure soak for the http client context-free path
(`reviews/issues/issue_481_http_context_free_abort_20261213.md`).

The one-off abort fired when a request with keyword budgets hit a port whose
server was not listening yet: the failure path released the request context
and malloc reported a bad free inside `HttpContextFree`. The soak replays
that load shape and asserts every call ends in the typed connection error
instead of a process abort.

## Run

```bash
output/bin/al tests/handover/http_free_soak/soak.al
```

Optional env:

- `SOAK_HTTP_ITERS`: call pairs per run (default 2000; each pair is one
  `http.get` and one `http.post` with `timeout` and `connectTimeout`
  keyword budgets).
- `SOAK_HTTP_PORT`: target port. Default 1 is refused on every platform;
  point it at a real service port before that server starts listening to
  replay the originally observed load shape exactly.

## What to watch

- Exit code 134 with `POINTER_BEING_FREED_WAS_NOT_ALLOCATED` on stderr: the
  original abort shape is back.
- With `AL_HTTP_LOG=0` the module emits libhv debug lines, including
  `[HttpContext] free ... resolved=... cancelled=... deferred=... errcode=...`
  at every release and a `[HttpContext] free ... suppressed` line whenever
  the reclaim-once guard absorbs a repeated call. Any suppressed line or an
  abort is a finding: attach the surrounding log window to the ticket.
