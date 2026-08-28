#!al
# Shadow-helper module named after the format intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:format"
}

function CoroProbe() {
  return "co-ok:format"
}

