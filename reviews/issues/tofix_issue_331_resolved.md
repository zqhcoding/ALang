# tofix_issue_331: Windows worker 栈下限按真实栈界推导

- **状态**: resolved（2026-12-07 审计方验收：Windows 实机守卫通过（票内记录）；GetCurrentThreadStackLimits 实栈界推导在树）
- **根因**: `RecordNativeStackFloor` 的 Windows 分支按「运行时处处 8MB 栈（main 走
  /STACK，workers 显式）」推导 `bindSp - 7MB` 下限；实际 `SpawnMnWorkers` 的 Windows
  分支是裸 `std::thread`（默认 1MB）。下限比真实栈底低 6MB，`NativeStackFloorBreached`
  在 worker 上永不触发，wait-chain 只剩 64 级封顶。
- **修复**（`lang/c/vm/core/mn/scheduler.cc`）:
  1. Windows 分支改 `GetCurrentThreadStackLimits` 取真实低/高界；
     `floor = low + reserve`，栈不足 2 倍 reserve 时把 reserve 缩到栈预算的四分之一。
     推导出的 floor 若不低于当前 sp 则退回 `nullptr`（只靠每级深度上限），避免误触发。
  2. Darwin 分支同样加保护：OS 回报的栈尺寸偏小、推导 floor 高于当前 sp 时退回
     `nullptr`，不再任意深度误报 “wait chain too deep”。
  3. Linux 分支加同一 `floor < sp` 保护。
  4. 头文件按需引入 `windows.h`，`_WIN32_WINNT` 设为 0x0602 以声明该 API。
- **验证**:
  - 本机（macOS arm64）release 增量构建通过；Linux/Darwin 分支的运行时行为不变。
  - Windows 构建主机（x64/MSVC，增量构建）：
    `tests/coroutine/test_co_wait_chain_native_stack.al` PASS。该守卫覆盖 wait-chain
    深链在 worker 栈上的触发与可捕获错误路径；下限值本身由
    `GetCurrentThreadStackLimits` 的真实栈界推导。
- **验收门槛**: Windows worker 上下限来自真实栈界；深链触发可捕获错误；注释与实现
  不再矛盾。
