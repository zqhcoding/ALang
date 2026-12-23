#!al
import pty
import fs
import sys

secret = sys.argv[1]
p = pty.spawn(["/bin/sh", "-c", "echo FOO=$FOO; echo SECRET=$AL_TEST_SECRET; pwd"], 24, 80,
              {"env": {"FOO": "bar"}, "clearEnv": true, "cwd": "/tmp"})
out = ""
for i : range(50) {
    chunk = p.read(200)
    out = out + chunk
    if out.find("FOO=bar") >= 0 && (out.find("/tmp") >= 0 || out.find("/private/tmp") >= 0) {
        break
    }
}
assert(out.find("FOO=bar") >= 0, "explicit env missing: " + out)
assert(out.find(secret) < 0, "host secret leaked into child env: " + out)
assert(out.find("SECRET=\r\n") >= 0 || out.find("SECRET=\n") >= 0, "empty secret expectation failed: " + out)
assert(out.find("/tmp") >= 0 || out.find("/private/tmp") >= 0, "cwd not applied: " + out)
p.close()
