#!al
# Shadow-helper module named after the sum intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:sum"
}

function CoroProbe() {
  return "co-ok:sum"
}

