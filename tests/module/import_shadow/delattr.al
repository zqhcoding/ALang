#!al
# Shadow-helper module named after the delattr intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:delattr"
}

function CoroProbe() {
  return "co-ok:delattr"
}

