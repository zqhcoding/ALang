# Issue #373: [vm·高] 比较语义三处不一致：融合字符串先比长度；LocalLocal bool/bytes 排序恒 false；基础同 tag 排序恒 true

- **分类**: VM 比较（语义分裂）
- **风险**: 高（同一表达式三种写法三种结果：`s = "b"; if s < "aa"` true、表达式形式 false；`a=true;b=false; if a > b` false；`[1] > [2]` 与 `[1] < [2]` 均 true）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证三处代码；P1 批次）

## 现象

1. `CompareLocalConstJumpFalse` 字符串分支：长度不等即按长度定序（memcmp 只在等长时执行）；pass 融合 `LoadLocal;LoadConst;Compare;JumpFalse` 时对常量类型与比较算符无任何限制 → 排序算符吃到长度优先语义。
2. `CompareLocalLocalJumpFalse` 委托 `CompareSlots`：bool/bool 与 bytes/bytes 只处理 Equal/NotEqual，排序 default false；基础 Slot 算子做完整值排序（false < true、memcmp）。
3. 基础 COMPARE_OP 对同 tag 非标量（list/对象）排序恒 true（`[1] > [2]` 与 `[1] < [2]` 均真）；SPEC 承诺返回 false。融合 LocalLocal 路径又返回 false（两表达式形式互相矛盾）。

## 影响

比较结果取决于操作数形状（局部/常量/表达式），静默走错分支。

## 修复方向

三处统一到单一比较函数：融合字符串删除长度优先（memcmp 全量）、LocalLocal 补 bool/bytes 排序、基础非标量排序定案为 false 并同步 SPEC。守卫：`"b" vs "aa"` 三形态、bool/bytes 局部对、`[1] vs [2]` 双向，三形态断言一致。
