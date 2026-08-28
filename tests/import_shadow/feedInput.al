#!al
# Shadow-helper module named after the feedInput intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:feedInput"
}

function CoroProbe() {
  return "co-ok:feedInput"
}

