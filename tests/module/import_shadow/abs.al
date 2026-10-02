#!al
# Shadow-helper module named after the abs intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:abs"
}

function CoroProbe() {
  return "co-ok:abs"
}

