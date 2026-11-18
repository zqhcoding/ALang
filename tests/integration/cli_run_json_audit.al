#!al
# Fixture: a gated audit-mode run writes a file (violation recorded, not
# denied) so the run --json envelope can assert structured events.
import fs

fs.writeFile("cli_run_json_tmp.txt", "x")
print("AUDIT-WROTE")
