# Spec 17.2.4 (host ownership patterns): the native-held surface is
# observable; listener-style registration without symmetry shows up in the
# canary's native-held bucket rather than silently leaking.
import gc
st = gc.stats()
assert(st.keys().contains("pendingDataReleases"), "native bookkeeping observable")
assert(st["pendingDataReleases"] >= 0, "well-typed bookkeeping")
print("17.2.4 OK")
