#!al
# Shadow-helper module named after the int intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:int"
}

function CoroProbe() {
  return "co-ok:int"
}

