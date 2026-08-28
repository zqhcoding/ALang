#!al
# Shadow-helper module named after the max intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:max"
}

function CoroProbe() {
  return "co-ok:max"
}

