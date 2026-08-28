#!al
# Shadow-helper module named after the readRaw intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:readRaw"
}

function CoroProbe() {
  return "co-ok:readRaw"
}

