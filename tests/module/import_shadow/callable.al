#!al
# Shadow-helper module named after the callable intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:callable"
}

function CoroProbe() {
  return "co-ok:callable"
}

