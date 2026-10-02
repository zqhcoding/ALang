#!al
# Shadow-helper module named after the input intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:input"
}

function CoroProbe() {
  return "co-ok:input"
}

