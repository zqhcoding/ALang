#!al
# Shadow-helper module named after the exec intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:exec"
}

function CoroProbe() {
  return "co-ok:exec"
}

