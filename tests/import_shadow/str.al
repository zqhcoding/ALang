#!al
# Shadow-helper module named after the str intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:str"
}

function CoroProbe() {
  return "co-ok:str"
}

