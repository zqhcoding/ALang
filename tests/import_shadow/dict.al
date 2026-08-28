#!al
# Shadow-helper module named after the dict intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:dict"
}

function CoroProbe() {
  return "co-ok:dict"
}

