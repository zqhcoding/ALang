#!al
# Shadow-helper module named after the enumerate intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:enumerate"
}

function CoroProbe() {
  return "co-ok:enumerate"
}

