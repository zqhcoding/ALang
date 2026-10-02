#!al
# Shadow-helper module named after the assert intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:assert"
}

function CoroProbe() {
  return "co-ok:assert"
}

