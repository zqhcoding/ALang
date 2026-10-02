#!al
# Shadow-helper module named after the hex intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:hex"
}

function CoroProbe() {
  return "co-ok:hex"
}

