#!al
# Shadow-helper module named after the sorted intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:sorted"
}

function CoroProbe() {
  return "co-ok:sorted"
}

