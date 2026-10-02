#!al
# Shadow-helper module named after the len intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:len"
}

function CoroProbe() {
  return "co-ok:len"
}

