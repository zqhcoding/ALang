#!al
# Shadow-helper module named after the dir intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:dir"
}

function CoroProbe() {
  return "co-ok:dir"
}

