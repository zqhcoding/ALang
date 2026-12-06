#!al
# Regression guard: the return-annotation runtime check compared bare slot
# tags, and containers map to the same slot tag as any class instance, so
# `function f() : list { return P() }` passed silently. The check now
# uses the same strictness as parameter annotations (containers matched by
# their container object, not by slot tag).
class P {
}

function f() : list {
  return P()
}

<: f()
<: "unreachable"
