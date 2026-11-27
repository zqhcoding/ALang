# tofix_issue_185: 深等待链嵌套泵击穿栈守卫页（SIGBUS）（red 方处置）

- **状态**: tofix（待审计方验收）
- **处置日期**: 2026-10-16
- **单据编号核对说明**: 本问题存在两份同号文件（同日先后建档的编号冲突，按协议
  文件编号递增应只保留一份编号；本会话按 186 号冲突的同款方式核对）：
  - `issue_185_wait_chain_native_stack_sigbus_20261014.md`（初版，现象 + 根因方向，
    状态行过期停留在 open）；
  - ASan 帧膨胀精修版（原独立文档，已并入 issue_185 主档"附"节）：
    ASan 下帧膨胀使 64 层上限本身就能击穿守卫页，当日完成修复）。
  两份描述同一缺陷族（嵌套等待泵的 native 栈核算），以下按合并后的终态记录。

## 修复（两段，均在树）
- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §13.2/§13.3（协程句柄与调度）、§22（递归/深度上限行）。深度核算与构建感知上限落实 §13.3 的恢复契约。

1. `bec46428`（精修版当日修复）：`kDefaultMaxWaitDriveDepth` 按构建类型取值——ASan 构建
   24（帧膨胀校准），其余 64；显式 `AL_CO_WAIT_CHAIN_DEPTH` 仍可覆盖。
   代码核验：`lang/c/vm/vm.h:1563-1567` ✓。
2. 后续批次（`e193a186`，#165 同批）的深度记账 + 备用信号栈现场排查链复用同一
   守卫，等待链守卫 `tests/coroutine/test_co_wait_chain_native_stack.al` 三模式
   逐轮长期在线。

## 验证

- 主轮 / 单 worker 轮：守卫 PASS（深度阈值内完成或抛可捕获 RuntimeError）。
- ASan + `AL_CO_SCHED_STRESS=on`：修复前 4/4 SIGBUS（guard-page，fault addr 恰在
  页边界下 8 字节、pc 在 SpawnCoroFromStack）→ 修复后 5/5 PASS（单据精修版记录）
  并在本会话套件三轮中持续通过（stress 轮 249/249 含该守卫）。
- 下游 safepoint 挂死形态（单据第 2 条现象）：深度记账落地后由 #165 的排查证据链
  覆盖；本会话 TSan 会话中下游 ut_event 套件多轮无挂死复现。
