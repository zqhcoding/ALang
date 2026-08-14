# SPEC §6.3.5 关键字参数 — 原生模块函数
# 原生模块函数在注册时提供参数名（RegisterFunctionN）后支持关键字参数。
import testNativeMod

# 按名重排，与声明顺序无关
assert(testNativeMod.kw(a=1, b="x", c=true) == "a=int,b=str,c=bool")
assert(testNativeMod.kw(c=true, a=1, b="x") == "a=int,b=str,c=bool")

# 位置 + 关键字混合（位置在前）
assert(testNativeMod.kw(1, c=false) == "a=int,b=void,c=bool")

# 缺席的可选参数以 void 传入（LANG_SLOT_VOID 检测）
assert(testNativeMod.kw(c=true) == "a=void,b=void,c=bool")

# 关键字参数原生函数可通过 CoroBlock 让出协程，恢复后行为一致
function KwYieldRunner(x) {
  return testNativeMod.kw_yield(x=x)
}
c = co KwYieldRunner("hello")
assert(c.result == "yield:hello")

# 未注册参数名的原生函数使用关键字参数报错
try {
  testNativeMod.return_arg(0, x=1)
  assert(false)
} catch e {
  assert(true)
}

# 未知参数名 / 重复参数 / 位置参数过多均报错
try {
  testNativeMod.kw(a=1, z=2)
  assert(false)
} catch e {
  assert(true)
}
try {
  testNativeMod.kw(1, a=2)
  assert(false)
} catch e {
  assert(true)
}
try {
  testNativeMod.kw(1, "x", true, 9)
  assert(false)
} catch e {
  assert(true)
}

<: "SPEC 6.3.5 native kwargs: PASS"