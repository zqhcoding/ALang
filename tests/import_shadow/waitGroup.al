#!al
# Shadow-helper module named after the waitGroup intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:waitGroup"
}

function CoroProbe() {
  return "co-ok:waitGroup"
}

