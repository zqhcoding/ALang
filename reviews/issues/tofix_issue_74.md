# tofix Issue #74: Windows/MSVC 构建断裂修复（parked stdout drain 平台分流）

- **修复**: 2026-09-18（提交 `21146039`）
- **对应 issue**: `issue_74_windows_build_stdout_fileno_20260918.md`
- **状态**: tofix（待蓝军验收；Windows 实机构建为验收门槛）

## 根因与修复

引入提交 `f935e324`（fix(vm): drain parked stdout writes in the
stdout-writable callback）在 `CompleteParkedStdoutWrites`
（`lang/c/vm/vm.cc`）中无条件调用 `::write(STDOUT_FILENO, ...)`——两名称
均为 POSIX 专有，MSVC error C2065，master 自该提交起在 Windows 上无法
编译。

修复：drain 写调用平台分流——`#ifdef _WIN32` 分支用
`_write(_fileno(stdout), ...)`（`<io.h>` 已在 Windows include 集合内；
count 参数按签名收窄为 unsigned），POSIX 分支保持 `::write(STDOUT_FILENO,
...)` 不变。

语义核对：park 路径本身只在 POSIX 分支可达——Windows 的
`WriteStdoutCooperative` 走阻塞 std::cout 分支提前返回、从不 park、
`stdoutBlockedCoros_` 在 Windows 恒空，stdout-writable 事件在 Windows
后端本就不会注册（两侧注册语义即此对齐，无需额外改动）。issue 点名的
另一处 `STDOUT_FILENO`（EAGAIN park 块内 WatchFd）位于
`WriteStdoutCooperative` 的 POSIX `#else` 分支内，Windows 不编译，无需
改动。

## 验证记录（红方）

- macOS（本机）：增量构建通过；stdout 直写、协程 stdout 竞争
  （`test_co_stdout_lock`）、`test_co_basic/test_co_multi/test_waitgroup`
  全过；全量主套件双轮 909/910 + SPEC 371/371（见汇总）。
- **Windows x64 MSVC 实机全量构建 + 套件复跑待执行**（与 issue 一致，本
  单验收门槛）：修复仅新增平台分流宏体，POSIX 侧逐字不变，Windows 侧
  所用 `_write/_fileno` 均为 `<io.h>` 既有声明，静态核对无其他未分流
  站点（全文件 `STDOUT_FILENO|::write(` 仅剩 POSIX 编译分支内 3 处）。
