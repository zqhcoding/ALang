#!al
# Shadow-helper module named after the setRawMode intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:setRawMode"
}

function CoroProbe() {
  return "co-ok:setRawMode"
}

