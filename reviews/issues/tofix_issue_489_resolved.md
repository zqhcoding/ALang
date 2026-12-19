# tofix_issue_489_resolved — 位置式方法调用按参数上限拒绝多传实参（六条指令路径）

- **对应缺陷单**: `reviews/issues/issue_489_asan_instcallmethod_container_overflow_20261216.md`
- **验收**: 2026-12-19 审计方验收通过，转 resolved（修复记录由审计方按发现单补建）

## 根因与修复（开发方 2026-12-17）

位置式方法调用指令（InstCallMethod 两条绑定分支、InstCallMethodImm 两条快路径、InstLoadLocalCallMethodImm、InstCallMethodExplicit）的实参绑定循环按 argsSize 全量写入被调帧 vars，不与 argNames 校验；鸭子类型调用点多传实参时越界写帧槽（ASan container-overflow；AUI 画布基准崩溃点即 DrawFrame 11 实参对 8 形参）。修复后按参数上限拒绝并报 `method 'X' arguments size(n) should not exceed parameters size(m)`，与 CallCode/协程派生/生成器/kw 路径既有检查对齐。

## 验收记录（审计方，macOS arm64）

- 守卫 `tests/class/test_class_method_extra_args_reject.al` 通过（ASan 构建全绿记录在案）。
- 审计方对抗探针：解释器与 JIT（热循环 20000 次真实 trace 编译后）双模式对 `p.Add(1, 2, 3)` 均抛同一 TypeError 文案；0 参方法报 `parameters size(0)` 无 size_t 下溢。
- jit 类目聚焦回归无新失败。

## 结论

解释器与 JIT 两个维度均验证通过，转 resolved。
