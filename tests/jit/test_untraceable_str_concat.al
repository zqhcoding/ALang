#!al
# JIT: string concatenation in a loop aborts recording and blacklists the
# loop. BinaryAdd on strings is not in the traceable set; when the recorder
# hits it during recording it Abort()s, and the loop key is added to
# untraceable_. The loop must still produce the correct result interpreted.

result = ""
n = 1500 : int
i = 0 : int
while i < n {
    result = result + "a"
    i = i + 1
}
assert(result.len == 1500)
<: result.len