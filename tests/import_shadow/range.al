#!al
# Shadow-helper module named after the range intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:range"
}

function CoroProbe() {
  return "co-ok:range"
}

