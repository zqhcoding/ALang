# Issue #370: [vm·高] 类型特化局部运算信任注解无运行时检查：int 注解经 /= 变 float 后读位垃圾；float 注解持 int 读出 NaN

- **分类**: 编译器 peephole + VM 融合指令（静默错误结果）
- **风险**: 高（`a : int = 5; a /= 2; a += 1` 输出位垃圾而非 3.5；`x : float = 0.5; x = GetInt(); x -= 0.5` 得 NaN——均为静默错误值）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-01，提交 299fe8cb：IncLocalInt/IncLocalFloat/DecLocalInt/DecLocalFloat/MulLocalInt/MulLocalFloat 六变体运行时按实际槽表示分派——预期类型走快路径、兄弟数值类型按实际表示计算、其余回退完整 fused handler；slice.cc 的 do_hot_IncLocalInt/IncLocalFloat 内联副本同步；守卫 tests/jit/test_typed_local_fused_dispatch.al（修复前 int 注解 `/=` 后 `+=` 输出位垃圾，修复后 3.5）。注解重赋值本就受编译器校验，守卫改用动态来源赋值构造迁移）

## 现象

pass 按 `varTypes[a]==int` 发 `IncLocalInt/DecLocalInt/MulLocalInt`；`DivLocalInt` 存回 Float（"int 注解局部在首次融合除法后迁移为 float"）而无任何后续检查/重注解。下一个 `+=` 仍按 IncLocalInt 执行，`GetInt()` 把 double 的 NaN-boxed 位重解释为 int。Float 变体对称：float 注解局部持运行期 int 槽时 `GetFloat()` 读出 NaN（DivLocalFloat 已修为运行时分派，其余三个没有）。普通重赋值与分支内赋值均不校验注解（编译侧根源，见票 #416）。

## 影响

带注解的累加循环是常见写法；静默垃圾值。

## 修复方向

三对运算补运行时 tag 检查（非预期类型回退通用路径），或 DivLocal 后把 varTypes 重标（保守：一律运行时检查）。守卫：int 注解 `/=` 后 `+=/-=/*=`、float 注解持 int 后三运算，断言 3.5/2.5 语义正确。
