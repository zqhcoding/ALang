#!al
# Child fixture: one http.staticFile call for the rootDir/urlPath given as
# argv, so a gated parent run can observe the fs.read decision on the
# resolved served path and the 404 contract for escapes. CapabilityError is
# reported as DENIED; other failures surface as the raw error name.
import http
import sys

req = {"path": sys.argv[2]}
try {
  resp = http.staticFile(req, sys.argv[1])
  print("STATUS=" + str(resp["status"]))
  print("BODY=" + str(resp["body"]))
} catch e : CapabilityError {
  print("DENIED " + e.capability)
}
