#!al
# Shadow-helper module named after the setattr intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:setattr"
}

function CoroProbe() {
  return "co-ok:setattr"
}

