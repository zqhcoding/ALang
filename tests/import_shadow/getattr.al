#!al
# Shadow-helper module named after the getattr intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:getattr"
}

function CoroProbe() {
  return "co-ok:getattr"
}

