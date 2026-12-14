# Issue #373: [vm·高] 比较语义三处不一致：融合字符串先比长度；LocalLocal bool/bytes 排序恒 false；基础同 tag 排序恒 true

- **分类**: VM 比较（语义分裂）
- **风险**: 高（同一表达式三种写法三种结果：`s = "b"; if s < "aa"` true、表达式形式 false；`a=true;b=false; if a > b` false；`[1] > [2]` 与 `[1] < [2]` 均 true）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 7ca37bf2：① CompareLocalConstJumpFalse 字符串分支（fused.cc 与 slice.cc 的 do_hot_ 内联副本两处）改全量字典序（公共前缀 memcmp + 长度决胜），`"b" < "aa"` 三形态一致 false；② CompareSlots 的 bool 分支补排序（false < true）、fallback 对全部六算符委托 Slot 算子（bytes memcmp 排序、非标量排序随之统一）；③ COMPARE_OP 宏同 tag 非标量分支排序定论 false（==/!= 仍按身份），表达式与融合形态互证一致。SPEC §4.2 类型规则表补 bytes 行。守卫 tests/operators/test_compare_semantics_unified.al（三形态字符串、bool 双形态、bytes、容器双向 + jump 形态断言；A/B 旧二进制容器排序 RED）。焦点回归 6 类全绿）

## 现象

1. `CompareLocalConstJumpFalse` 字符串分支：长度不等即按长度定序（memcmp 只在等长时执行）；pass 融合 `LoadLocal;LoadConst;Compare;JumpFalse` 时对常量类型与比较算符无任何限制 → 排序算符吃到长度优先语义。
2. `CompareLocalLocalJumpFalse` 委托 `CompareSlots`：bool/bool 与 bytes/bytes 只处理 Equal/NotEqual，排序 default false；基础 Slot 算子做完整值排序（false < true、memcmp）。
3. 基础 COMPARE_OP 对同 tag 非标量（list/对象）排序恒 true（`[1] > [2]` 与 `[1] < [2]` 均真）；SPEC 承诺返回 false。融合 LocalLocal 路径又返回 false（两表达式形式互相矛盾）。

## 影响

比较结果取决于操作数形状（局部/常量/表达式），静默走错分支。

## 修复方向

三处统一到单一比较函数：融合字符串删除长度优先（memcmp 全量）、LocalLocal 补 bool/bytes 排序、基础非标量排序定论为 false 并同步 SPEC。守卫：`"b" vs "aa"` 三形态、bool/bytes 局部对、`[1] vs [2]` 双向，三形态断言一致。
