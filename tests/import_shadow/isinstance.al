#!al
# Shadow-helper module named after the isinstance intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:isinstance"
}

function CoroProbe() {
  return "co-ok:isinstance"
}

