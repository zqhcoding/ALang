# tofix_issue_610 — test_co_intrinsic_direct 第 9 项改为启动读协程之前投喂（#610）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_610_co_intrinsic_direct_guard_feeds_after_spawn_20261231.md`

## 修复内容

`tests/coroutine/test_co_intrinsic_direct.al` 第 9 项：直接形态的 `co readLine()` 改为在启动之前 `feedInput("early")`，
断言结果是 `early`；新增函数形态 `ReadFedLine`（协程内部先 `feedInput("hello")` 再 `readLine()`），断言结果是 `hello`。
注释写明原因：测试环境的标准输入已经处于文件结束，文件结束状态到达输入队列的时机不能与启动之后的投喂排序，
读协程在文件结束状态生效后读取时按输入契约返回 `void`。

## 守卫

本用例自身。

## 验证记录（2026-12-31）

- Windows x64 构建主机，`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`：修复前两个构建分别判负 5/128 与 1/160；
  修复后连续 160 次通过。
- macOS arm64 release：stress 调度、`AL_CO_MN=2`、`AL_CO_MN=0`、默认四种环境各 10 次全部通过。
- Linux x86_64 release（最终全量回归环境）：stress 调度、`AL_CO_MN=2`、默认三种环境各 10 次全部通过。

## 审计方验收记录（2027-01-02）

守卫改写经审读认可：第 9 项改为启动读协程之前投喂，新增函数形态 `ReadFedLine` 覆盖协程内部投喂，注释写明测试环境的标准输入已处于
文件结束。Windows x64 构建主机树 `4a01c033d` 的压力调度轮通过；macOS arm64 压力调度环境 40 次运行通过。该判负只在 Windows 上
出现，修复前的对照采用开发方的 Windows 数据（两个构建分别判负 5/128 与 1/160）。
