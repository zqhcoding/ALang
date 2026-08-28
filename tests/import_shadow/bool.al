#!al
# Shadow-helper module named after the bool intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:bool"
}

function CoroProbe() {
  return "co-ok:bool"
}

