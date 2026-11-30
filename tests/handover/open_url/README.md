# os.openUrl acceptance (handover case)

This case opens a URL with the platform's default handler. It needs a desktop
session with a default browser, so it runs manually and is not part of the
default suite.

## Run

```
OPEN_URL_TEST_URL=https://example.com/ output/bin/al tests/handover/open_url/open_url.al
```

The variable is optional and defaults to `https://example.com/`.

## Expected

The default browser opens the URL (a new tab or window). The driver prints
`opened: <url>` and `open_url: PASS`. On failure the driver reports the
`OSError` raised by the platform opener.
