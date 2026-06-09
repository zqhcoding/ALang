#!al
# allin_base.al — Covers: tokens, literals, types, operators, control flow,
#   intrinsics, I/O, string/list/set/dict methods, fstr, type annotations,
#   augmented assignments, slicing, subscript, eval/exec

# Token types: Keyword, Identifier, Literal, Separator, Operator, Comment
// slash comment
# hash comment

# Literal types: bool, int, float, str, fstr, list, set, dict, void
b = true
i = 42
f = 3.14
s = "hello world"
fs = %"i={i}, f={f}"
arr = [1, 2, 3]
st = {10, 20, 30}
d = {"a": 1, "b": 2}
v = void

# Type annotations (TypeDecl, TypeAnnotated, Wildcard)
n : int = 100
nums : list[str] = ["x", "y"]
wild : list[*] = [1, "a", 3.0]

# All operators (Binary + Unary)
add = i + 10               # BinaryAdd
sub = i - 5                # BinarySub
mul = i * 2                # BinaryMul
div = i / 4                # BinaryDiv
mod = i % 10               # BinaryMod
neg = -i                   # UnaryMinus
not_ = not b               # UnaryNot
cmp_eq = i == 42           # Compare ==
cmp_ne = i != 0            # Compare !=
cmp_gt = i > 10            # Compare >
cmp_lt = i < 100           # Compare <
cmp_ge = i >= 42           # Compare >=
cmp_le = i <= 42           # Compare <=

# Augmented assignments (AugAssign)
cnt = 0
cnt += 1                   # IncLocal
cnt -= 1                   # DecLocalInt
cnt *= 2                   # MulLocalInt
cnt /= 1                   # DivLocalInt
cnt %= 3                   # BinaryMod + StoreLocal

# Control flow: If (JumpTrue/JumpFalse/Jump, Compare)
if i > 0 {
    <: "positive\n"
} else if i == 0 {
    <: "zero\n"
} else {
    <: "negative\n"
}

# While (Break, Continue)
w = 0
while w < 3 {
    if w == 1 {
        w += 1
        continue
    }
    <: w
    <: "\n"
    w += 1
}

# For (For stmt, range)
for elem : range(5) {
    <: elem
}

# Pass
pass

# Function definitions (DefineFunc, ReturnVal, CallDirect)
function Double(x) { return x * 2 }
function Add(a, b) { return a + b }

r1 = Double(21)
<: r1
<: "\n"

# CallDirectLocalConstSub (when calling function with local - const arg)
r3 = Double(i - 1)

# Default params
function Greet(name, prefix="Hello") {
    <: prefix <: " " <: name <: "\n"
}
Greet("World")
Greet("A-Lang", "Hi")

# StdCout
<: "StdCout output\n"

# Subscript (LoadSubscript / StoreSubscript)
val = arr[1]
arr[1] = 99
d["c"] = 3

# Slicing (LoadSlice)
sl = arr[0:2]
ssl = s[1:5]
rsl = arr[::-1]

# UnaryTilde
rev = ~arr

# String methods (CallMethod)
<: s.upper() <: "\n"
<: s.trim() <: "\n"
<: s.find("lo") <: "\n"
<: s.replace("world", "A-Lang") <: "\n"

# List methods (CallMethod)
arr2 = [3, 1, 4, 1, 5]
arr2.sort()
<: arr2.join(",") <: "\n"
<: arr2.len <: "\n"

# List map/filter/reduce (CallMethod with closure)
mapSrc = [1, 2, 3]
mapped = mapSrc.map(Double)
<: mapped <: "\n"

# Dict methods (CallMethod)
<: d.keys() <: "\n"
<: d.len <: "\n"
<: d.get("a") <: "\n"

# Set methods (CallMethod)
<: st.contains(10) <: "\n"
<: st.toList() <: "\n"

# All intrinsics (LoadIntrin / CallIntrin)
<: type(i).name <: "\n"
<: type(s).name <: "\n"
<: type(arr).name <: "\n"
<: len(arr) <: "\n"
<: chr(65) <: "\n"
<: ord("A") <: "\n"
<: abs(-5) <: "\n"
<: min(3, 7) <: "\n"
<: max(3, 7) <: "\n"
<: bool(0) <: "\n"
<: int(3.14) <: "\n"
<: float(42) <: "\n"
<: str(42) <: "\n"

# Block / scoping (EnterBlock)
{
    blockVar = 999
    <: blockVar <: "\n"
}

# Name-based access in eval context (LoadName / StoreName)
evalResult = eval("1 + 2")
<: evalResult <: "\n"

# DeclareVar (uninitialized type declaration)
z : int
z = 50
<: z <: "\n"

# --- Optimized instruction patterns ---
# TailCallSelf: self-recursive tail call
function FibTail(n, a, b) {
    if n == 0 { return a }
    return FibTail(n - 1, b, a + b)   # TailCallSelf
}
<: FibTail(5, 0, 1) <: "\n"

# ArithLocalFusion: vars[a] += vars[b] (after initial assign from vars)
x = 10
y = 5
x += y                        # ArithAddLocal (vars[x] += vars[y])
x -= y                        # ArithSubLocal
<: x <: "\n"

# IncLocalInt/Float: typed increment (triggered by pass)
floatCnt = 1.5
floatCnt += 0.5               # IncLocalFloat (float increment)
intCnt = 10
intCnt += 3                   # IncLocalInt (int increment)
<: floatCnt <: "\n"
<: intCnt <: "\n"

# CompareLocalLocalJumpFalse: vars[a] OP vars[b]
a = 10
b = 20
if a < b { <: "a < b\n" }    # CompareLocalLocalJumpFalse

# More ArithLocalFusion patterns
m1 = 6
m2 = 3
m1 *= m2                      # ArithMulLocal (vars[m1] *= vars[m2])
d1 = 12.0
d2 = 4.0
d1 /= d2                      # ArithDivLocal (vars[d1] /= vars[d2])
<: m1 <: "\n"
<: d1 <: "\n"

# DecLocalFloat: float decrement by float constant
fVal = 10.0
fVal -= 2.5                   # DecLocalFloat
<: fVal <: "\n"

# MulLocalFloat: float multiply by float constant
fMul = 5.0
fMul *= 1.5                   # MulLocalFloat
<: fMul <: "\n"

# DivLocalFloat: float divide by float constant
fDiv = 20.0
fDiv /= 2.5                   # DivLocalFloat
<: fDiv <: "\n"

# --- Trigger remaining instruction patterns ---
# JumpTrue: condition where true branch is common
flag = true
if flag { <: "flag is true\n" }   # CompareJumpTrue or JumpTrue

# StdCin (commented to avoid interactive block)
# >: userInput                  # StdCin (requires terminal input)

# EnterBlock (bare scoping block with variable)
{
    inner = "inside block"
    <: inner <: "\n"
}

# CallDirectLocalConstSub: call func(local - constant) pattern
function SubOne(x) { return x - 1 }
<: SubOne(i - 10)             # CallDirectLocalConstSub