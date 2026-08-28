#!al
# Shadow-helper module named after the hasattr intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:hasattr"
}

function CoroProbe() {
  return "co-ok:hasattr"
}

