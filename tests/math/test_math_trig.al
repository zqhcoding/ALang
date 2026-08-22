# Test math trigonometric functions - SPEC 12.3.4
import math

# sin
assert(type(math.sin(0)).name == "float")
assert(math.sin(0) == 0.0)
# sin(pi/2) = 1
assert(math.sin(math.pi / 2.0) > 0.9999)
assert(math.sin(math.pi / 2.0) < 1.0001)
# sin(pi) ≈ 0 (with floating-point tolerance)
sp = math.sin(math.pi)
assert(sp > -0.0001)
assert(sp < 0.0001)

# cos
assert(type(math.cos(0)).name == "float")
assert(math.cos(0) == 1.0)
# cos(pi) = -1
cp = math.cos(math.pi)
assert(cp > -1.0001)
assert(cp < -0.9999)

# tan
assert(type(math.tan(0)).name == "float")
assert(math.tan(0) == 0.0)
# tan(pi/4) = 1
tp = math.tan(math.pi / 4.0)
assert(tp > 0.9999)
assert(tp < 1.0001)

# asin
assert(type(math.asin(0)).name == "float")
assert(math.asin(0) == 0.0)
# asin(1) = pi/2
a1 = math.asin(1.0)
assert(a1 > 1.5707)
assert(a1 < 1.5708)

# acos
assert(type(math.acos(1)).name == "float")
assert(math.acos(1.0) == 0.0)
# acos(0) = pi/2
ac0 = math.acos(0.0)
assert(ac0 > 1.5707)
assert(ac0 < 1.5708)

# atan
assert(type(math.atan(0)).name == "float")
assert(math.atan(0) == 0.0)
# atan(1) = pi/4
at1 = math.atan(1.0)
assert(at1 > 0.7853)
assert(at1 < 0.7854)

# atan2
assert(type(math.atan2(0, 0)).name == "float")
# atan2(0, 0) = 0
assert(math.atan2(0.0, 0.0) == 0.0)
# atan2(1, 0) = pi/2
at2_y = math.atan2(1.0, 0.0)
assert(at2_y > 1.5707)
assert(at2_y < 1.5708)
# atan2(0, 1) = 0
assert(math.atan2(0.0, 1.0) == 0.0)
# atan2(1, 1) = pi/4
at2_11 = math.atan2(1.0, 1.0)
assert(at2_11 > 0.7853)
assert(at2_11 < 0.7854)
# atan2(-1, -1) = -3pi/4
at2_nn = math.atan2(-1.0, -1.0)
assert(at2_nn < -2.3561)
assert(at2_nn > -2.3563)

# Accepts int args (returns float)
assert(math.sin(0) == 0.0)
assert(math.cos(0) == 1.0)

# Accepts negative args
assert(math.sin(-0.0) == 0.0)

print("test_math_trig: PASS")
