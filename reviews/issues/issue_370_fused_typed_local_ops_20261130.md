# Issue #370: [vm·高] 类型特化局部运算信任注解无运行时检查：int 注解经 /= 变 float 后读位垃圾；float 注解持 int 读出 NaN

- **分类**: 编译器 peephole + VM 融合指令（静默错误结果）
- **风险**: 高（`a : int = 5; a /= 2; a += 1` 输出位垃圾而非 3.5；`x : float = 0.5; x = GetInt(); x -= 0.5` 得 NaN——均为静默错误值）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证（fusion 选择只看 varTypes、GetInt/GetFloat 无类型检查、DivLocalInt 注释承认类型迁移）；P1 批次）

## 现象

pass 按 `varTypes[a]==int` 发 `IncLocalInt/DecLocalInt/MulLocalInt`；`DivLocalInt` 存回 Float（"int 注解局部在首次融合除法后迁移为 float"）而无任何后续检查/重注解。下一个 `+=` 仍按 IncLocalInt 执行，`GetInt()` 把 double 的 NaN-boxed 位重解释为 int。Float 变体对称：float 注解局部持运行期 int 槽时 `GetFloat()` 读出 NaN（DivLocalFloat 已修为运行时分派，其余三个没有）。普通重赋值与分支内赋值均不校验注解（编译侧根源，见票 #416）。

## 影响

带注解的累加循环是常见写法；静默垃圾值。

## 修复方向

三对运算补运行时 tag 检查（非预期类型回退通用路径），或 DivLocal 后把 varTypes 重标（保守：一律运行时检查）。守卫：int 注解 `/=` 后 `+=/-=/*=`、float 注解持 int 后三运算，断言 3.5/2.5 语义正确。
