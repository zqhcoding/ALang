#!al
# Shadow-helper module named after the id intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:id"
}

function CoroProbe() {
  return "co-ok:id"
}

