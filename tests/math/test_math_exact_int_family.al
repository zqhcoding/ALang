#!al
# Guard: the math module keeps int64 arithmetic exact and rejects the
# documented inputs. sum/prod/clamp accumulate in int64 for all-int input
# (the double round-trip lost bits past 2^53), lcm checks its multiplication
# against overflow, statistics functions reject dicts and sets instead of
# reading them as empty lists, and pow(-2, NaN) follows the IEEE result.
import math

failures = ""

# Arm 1: exact int64 accumulation past the double boundary.
big = 9007199254740993  # 2^53 + 1
r = math.sum([big, 1, 2])
if r != big + 3 {
    failures += "math.sum lost low bits past 2^53; got: " + str(r) + "; "
}
r = math.prod([big, 1])
if r != big {
    failures += "math.prod lost low bits past 2^53; got: " + str(r) + "; "
}
r = math.clamp(big, 1, big + 1)
if r != big {
    failures += "math.clamp lost low bits past 2^53; got: " + str(r) + "; "
}
r = math.clamp(big + 5, 1, big + 1)
if r != big + 1 {
    failures += "math.clamp hi bound broke on big ints; got: " + str(r) + "; "
}

# Arm 2: lcm detects multiplication overflow and keeps exact products.
raised = false
try {
    math.lcm(4611686018427387904, 3)
} catch e : OverflowError {
    raised = true
}
if !raised {
    failures += "lcm wrapped past int64 without OverflowError; "
}
r = math.lcm(4294967296, 4294967296)
if r != 4294967296 {
    failures += "lcm(2^32, 2^32) wrapped to " + str(r) + "; "
}

# Arm 3: statistics functions reject non-list containers.
for form : ["math.sum({\"a\": 1})", "math.mean({1, 2})", "math.variance({1, 2})", "math.median({1, 2})"] {
    raised = false
    fn = form[0:form.find("(")]
    try {
        if fn == "math.sum" {
            math.sum({"a": 1})
        } else if fn == "math.mean" {
            math.mean({1, 2})
        } else if fn == "math.variance" {
            math.variance({1, 2})
        } else {
            math.median({1, 2})
        }
    } catch e : TypeError {
        raised = true
    }
    if !raised {
        failures += "statistics function accepted a non-list container: " + form + "; "
    }
}

# Arm 4: NaN exponent reaches pow() (IEEE NaN, not a domain error).
nan = math.log(0) - math.log(0)
r = math.pow(-2, nan)
if r == r {
    failures += "pow(-2, NaN) did not produce NaN; got: " + str(r) + "; "
}

assert(failures == "", failures)
<: "test_math_exact_int_family: PASS"
