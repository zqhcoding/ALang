#!al
# Shadow-helper module named after the eprint intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:eprint"
}

function CoroProbe() {
  return "co-ok:eprint"
}

