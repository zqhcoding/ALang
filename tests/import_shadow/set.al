#!al
# Shadow-helper module named after the set intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:set"
}

function CoroProbe() {
  return "co-ok:set"
}

