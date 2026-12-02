#!al
# Guard: "5:list" no longer builds a garbage list constant that explodes
# far away with "unexpected constant type" - the annotation parse rejects
# it at the assignment with a positioned type error.
x = 5:list
