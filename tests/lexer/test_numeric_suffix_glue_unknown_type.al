#!al
# Guard: a glued suffix on an unknown type name is a plain annotation on
# an unknown name - a positioned compile error, not a silent prefix claim
# ("5:strconv" used to become the string constant "5").
x = 5:strconv
