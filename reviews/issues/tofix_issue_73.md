# tofix Issue #73: 归因勘误——非 CSE，是临时对象生命周期 × Slab 地址重用（处置 non-issue）

- **处置**: 2026-09-18（红方精确归因，无实现改动）
- **对应 issue**: `issue_73_id_cse_identity_20260917.md`
- **状态**: non-issue（归因勘误：行为与 CPython id() 语义一致；待蓝军复核）

## 勘误：根因不是语句级 CSE

issue 假设编译器 pass 对相同内建调用子表达式做了语句级去重。实测排除：

- `id([1]) == id([1])` 以 `-c` 打印字节码，两个完整的
  `LoadIntrin(id)/LoadIntrin(list)/LoadConst(1)/CallIntrin/CallIntrin`
  序列**全部在场**——不存在任何 CSE/去重 pass 干预；
- 常量/公共子表达式类 pass（`lang/c/compiler/pass/bytecode_passes.cc`）
  均为字节码融合（LoadConst+Binary 等相邻指令合并），无表达式级去重。

## 真实机制

`id([1])` 的求值顺序：第一个 `[1]` 构造（GcNew，Slab 分配）→ `id` 取指针
返回 int → 实参弹出后引用计数归零、**立即释放** → 第二个 `[1]` 构造时
Slab 分配器重用同一槽位 → 两次 `id()` 返回同一地址。两次 id 采样之间对象
**从未同时存活**，指针相等是分配器地址重用的平凡结果。

对照组（均实测符合）：命名变量 `id(p) != id(q)` → true（两对象同时存活，
指针不等）；别名 `id(p) == id(r)` → true（同一对象）。

## 与 SPEC 及 CPython 的一致性

- §18.6：`id(x)` 返回对象唯一标识（地址或指针）——未承诺跨对象生命周期的
  标识稳定性；
- §4.2：同类型容器 `==` 为指针相等（两个同时存活的 `[1]` 比较为 false）——
  与「两个不共存的临时 id 相同」并无矛盾：两者回答的是不同问题；
- CPython 同形态行为一致（`id([1]) == id([1])` 亦为 True，同为引用计数
  释放后地址重用），属语言文档化的经典注意点而非实现缺陷。

## 建议

无需代码改动；`tests/builtin/test_builtin_misc_battery.al` 已钉定的命名
变量 id 契约即全部可移植语义面。若后续要规避误读，可在 SPEC §18.6 `id()`
行补注「临时对象的 id 仅在该对象存活期间有意义（对象释放后地址可能被
重用）」——留待所有者定夺。
