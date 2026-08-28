#!al
# Shadow-helper module named after the hash intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:hash"
}

function CoroProbe() {
  return "co-ok:hash"
}

