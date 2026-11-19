#!al
# Positive pins: scoping model is function-scoped -- a variable created
# inside an if/while/for body (or a bare block) is visible after the block
# within the same function. the reference does not state block scoping explicitly;
# this pins the observed function-scoped model (reviews/issues/ carries the
# ambiguity entry).

if (true) {
    blkVar = 42
}
assert(blkVar == 42, "variable created in if body must be visible after the block")

i = 0
while (i < 3) {
    innerVar = "created-" + str(i)
    i += 1
}
assert(innerVar == "created-2", "variable created in while body keeps the last value, got " + innerVar)

for k : [1, 2, 3] {
    feVar = k * 10
}
assert(feVar == 30, "variable created in for body keeps the last value, got " + str(feVar))

{
    bareBlockVar = 7
}
assert(bareBlockVar == 7, "variable created in a bare block is visible after it")

# deeply nested blocks still share the function scope
{
    {
        {
            deepVar = 99
        }
    }
}
assert(deepVar == 99, "deeply nested block variable is visible outside")

# blocks read and write outer variables in place (no per-block copy)
outerAcc = 1
{
    outerAcc += 10
    {
        outerAcc += 100
    }
}
assert(outerAcc == 111, "blocks mutate the enclosing variable in place, got " + str(outerAcc))

<: "PASS: block scope visibility"
