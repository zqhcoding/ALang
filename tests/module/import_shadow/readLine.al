#!al
# Shadow-helper module named after the readLine intrinsic: Probe/CoroProbe return
# distinct markers proving the imported module binding (not the intrinsic) is used.
function Probe() {
  return "ok:readLine"
}

function CoroProbe() {
  return "co-ok:readLine"
}

