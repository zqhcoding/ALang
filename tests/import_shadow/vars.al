#!al
# Shadow-helper module named after the vars intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:vars"
}

function CoroProbe() {
  return "co-ok:vars"
}

