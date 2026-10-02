#!al
# Shadow-helper module named after the zip intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:zip"
}

function CoroProbe() {
  return "co-ok:zip"
}

