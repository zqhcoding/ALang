#!al
# Guard: the inverse-hyperbolic and special-function family keeps its domain
# contracts (acosh on [1, +inf) with the boundary value valid, atanh on the
# open interval (-1, 1) with both boundaries rejected), the error-function
# and gamma family passes infinities and NaN through libm semantics without
# throwing (erf/erfc map +-inf to +-1/1/0/2, tgamma/lgamma return inf or NaN
# on pole inputs), overflow guards throw OverflowError for pow/exp/ldexp
# while sinh/cosh return inf without throwing, and fmod follows the C sign
# rule with a NaN result for a zero divisor.
import math

failures = ""

# Arm 1: acosh domain [1, +inf), boundary valid, NaN passes through.
if math.acosh(1) != 0.0 {
    failures += "acosh(1) boundary broke; "
}
if !math.isnan(math.acosh(math.nan)) {
    failures += "acosh(NaN) must pass NaN through; "
}
for bad : [0.5, -1] {
    raised = false
    try {
        math.acosh(bad)
    } catch e : DomainError {
        raised = true
    }
    if !raised {
        failures += "acosh(" + str(bad) + ") must raise DomainError; "
    }
}

# Arm 2: atanh open domain (-1, 1), both boundaries rejected, NaN passes.
if math.isnan(math.atanh(math.nan)) != true {
    failures += "atanh(NaN) must pass NaN through; "
}
for bad : [1, -1, 1.5, -1.5] {
    raised = false
    try {
        math.atanh(bad)
    } catch e : DomainError {
        raised = true
    }
    if !raised {
        failures += "atanh(" + str(bad) + ") must raise DomainError; "
    }
}

# Arm 3: erf/erfc infinity mapping.
if math.erf(0) != 0.0 || math.erf(math.inf) != 1.0 || math.erf(-math.inf) != -1.0 {
    failures += "erf infinity mapping broke; "
}
if math.erfc(0) != 1.0 || math.erfc(math.inf) != 0.0 || math.erfc(-math.inf) != 2.0 {
    failures += "erfc infinity mapping broke; "
}

# Arm 4: gamma family passthrough - poles yield inf/NaN, no throw.
if math.tgamma(5) != 24.0 {
    failures += "tgamma(5) broke; "
}
if math.isinf(math.tgamma(0)) != true || math.isnan(math.tgamma(-1)) != true {
    failures += "tgamma pole passthrough broke; "
}
if math.isinf(math.lgamma(-1)) != true || math.isinf(math.lgamma(0)) != true {
    failures += "lgamma pole passthrough broke; "
}
if !math.isnan(math.tgamma(math.nan)) || !math.isnan(math.lgamma(math.nan)) {
    failures += "gamma NaN propagation broke; "
}

# Arm 5: overflow guards throw for pow/exp/ldexp; hyperbolic returns inf.
raised = false
try {
    math.pow(10, 309)
} catch e : OverflowError {
    raised = true
}
if !raised {
    failures += "pow overflow must raise OverflowError; "
}
raised = false
try {
    math.exp(710)
} catch e : OverflowError {
    raised = true
}
if !raised {
    failures += "exp overflow must raise OverflowError; "
}
raised = false
try {
    math.ldexp(1.0, 2000)
} catch e : OverflowError {
    raised = true
}
if !raised {
    failures += "ldexp overflow must raise OverflowError; "
}
if math.ldexp(0, 2000) != 0.0 {
    failures += "ldexp(0, huge) must stay zero; "
}
raised = false
try {
    math.ldexp(1.0, 0.5)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "ldexp with a non-int exponent must raise TypeError; "
}
if math.isinf(math.sinh(1000)) != true || math.isinf(math.cosh(1000)) != true {
    failures += "hyperbolic overflow must return inf without throwing; "
}

# Arm 6: fmod sign follows the dividend; zero divisor is NaN.
if math.fmod(-10.5, 3) != -1.5 || math.fmod(10.5, -3) != 1.5 || math.fmod(-10.5, -3) != -1.5 {
    failures += "fmod sign semantics broke; "
}
if math.isnan(math.fmod(1, 0)) != true {
    failures += "fmod(x, 0) must produce NaN; "
}
if math.fmod(2, math.inf) != 2.0 {
    failures += "fmod(x, inf) must return x; "
}

# Arm 7: gcd/lcm argument validation.
raised = false
try {
    math.gcd(0, 12)
} catch e : ValueError {
    raised = true
}
if !raised {
    failures += "gcd(0, x) must raise ValueError; "
}
raised = false
try {
    math.lcm(0, 5)
} catch e : ValueError {
    raised = true
}
if !raised {
    failures += "lcm(0, x) must raise ValueError; "
}
raised = false
try {
    math.gcd(12.0, 18)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "gcd with a float argument must raise TypeError; "
}
if math.gcd(-12, 18) != 6 {
    failures += "gcd must accept negatives; "
}

assert(failures == "", failures)
<: "test_math_special_domain: PASS"
