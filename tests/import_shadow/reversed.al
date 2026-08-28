#!al
# Shadow-helper module named after the reversed intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:reversed"
}

function CoroProbe() {
  return "co-ok:reversed"
}

