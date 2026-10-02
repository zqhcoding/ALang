#!al
# Shadow-helper module named after the all intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:all"
}

function CoroProbe() {
  return "co-ok:all"
}

