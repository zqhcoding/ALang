#!al
# Fixture module for the namespace cycle-anchor guard. Imported WITH an
# initializer pair (pairCount>0) so its namespace is NOT cached in
# moduleCache_ - the exact shape whose namespace the trial-deletion
# collector used to reclaim while live frames still loaded its symbols.
# Module locals are module globals (namespace attrs).

MOD_PARAM = "default"

function AnchorValue() {
    return "anchor-" + MOD_PARAM
}
