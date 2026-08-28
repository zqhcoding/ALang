#!al
# Shadow-helper module named after the fstr intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:fstr"
}

function CoroProbe() {
  return "co-ok:fstr"
}

