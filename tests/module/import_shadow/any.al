#!al
# Shadow-helper module named after the any intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:any"
}

function CoroProbe() {
  return "co-ok:any"
}

