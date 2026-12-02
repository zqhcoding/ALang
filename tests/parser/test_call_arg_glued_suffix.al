#!al
# Guard: a glued numeric suffix in call-argument position must be rejected
# exactly like the spaced annotation form "f(5 : int)" (SPEC: call arguments
# take no suffix annotations; conversions go through int()/float()/str()).
function g(v) { return v }
print(g(5:int))
