#!al
# Shadow-helper module named after the println intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:println"
}

function CoroProbe() {
  return "co-ok:println"
}

