#!al
# Fixture: a gated audit-mode run writes a file (violation recorded, not
# denied) so the run --json envelope can assert structured events. The
# write lands in the system temporary area via os.tmpDir() - an absolute
# path independent of the caller's working directory - and the fixture
# removes it right after, so no run leaves a scratch file behind.

import fs
import os

payload = os.tmpDir() + "/_al_cli_run_json_audit.txt"
fs.writeFile(payload, "x")
fs.removeFile(payload)
print("AUDIT-WROTE")
