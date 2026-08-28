#!al
# Shadow-helper module named after the filter intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:filter"
}

function CoroProbe() {
  return "co-ok:filter"
}

