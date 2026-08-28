#!al
# Shadow-helper module named after the next intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:next"
}

function CoroProbe() {
  return "co-ok:next"
}

