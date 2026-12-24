#!al
# Guard: the Call and CallEx contracts. Call runs a callee without a
# receiver; CallEx hands a native callee the receiver given in its options
# and resolves keyword arguments against the parameter names of the callee.
# A parameter the callee does not declare leaves a pending TypeError.

import api_probe_mod

class Tagged {
  tag = 0
}

tagged = Tagged(tag = 41)

# A module-level call runs on the module namespace: no tag attribute there.
assert(api_probe_mod.receiverTag() == -2, %"a module-level call has the namespace as receiver, got: {api_probe_mod.receiverTag()}")

# Call: the callee runs without a receiver.
withoutReceiver = api_probe_mod.callWithoutReceiver(api_probe_mod.receiverTag)
assert(withoutReceiver == -1, %"Call runs the callee without a receiver, got: {withoutReceiver}")

# CallEx: the receiver of the options reaches the native callee.
withReceiver = api_probe_mod.callWithReceiver(api_probe_mod.receiverTag, tagged)
assert(withReceiver == 41, %"CallEx hands the receiver to the native callee, got: {withReceiver}")

# Keyword arguments: a positional argument fills its own index, a named one
# the parameter of that name, and an unfilled parameter takes its default.
function KeywordTarget(a, b = 100, c = 200) {
  return a + b + c
}

sum = api_probe_mod.callKeyword(KeywordTarget)
assert(sum == 104, %"CallEx resolves keyword arguments and defaults, got: {sum}")

# A parameter the callee does not declare is a pending TypeError.
verdict = api_probe_mod.callKeywordStatus(KeywordTarget)
assert(verdict == 1, %"an unknown keyword name leaves a pending TypeError, got: {verdict}")

<: "PASS: Call and CallEx honor the receiver and keyword contracts"
