#!al
# Shadow-helper module named after the print intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:print"
}

function CoroProbe() {
  return "co-ok:print"
}

