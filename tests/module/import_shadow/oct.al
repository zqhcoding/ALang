#!al
# Shadow-helper module named after the oct intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:oct"
}

function CoroProbe() {
  return "co-ok:oct"
}

