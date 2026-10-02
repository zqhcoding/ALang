#!al
# Shadow-helper module named after the tensor intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:tensor"
}

function CoroProbe() {
  return "co-ok:tensor"
}

