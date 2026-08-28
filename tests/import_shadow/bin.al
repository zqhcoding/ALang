#!al
# Shadow-helper module named after the bin intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:bin"
}

function CoroProbe() {
  return "co-ok:bin"
}

