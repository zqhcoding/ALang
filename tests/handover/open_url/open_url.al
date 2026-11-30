# Manual acceptance for os.openUrl: the default browser must open the URL.
# Run from the repository root:
#   OPEN_URL_TEST_URL=https://example.com/ output/bin/al tests/handover/open_url/open_url.al
import os

url = os.getEnv("OPEN_URL_TEST_URL", "https://example.com/")
os.openUrl(url)
<: "opened: " + url
print("open_url: PASS")
