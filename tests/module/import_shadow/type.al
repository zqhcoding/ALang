#!al
# Shadow-helper module named after the type intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:type"
}

function CoroProbe() {
  return "co-ok:type"
}

