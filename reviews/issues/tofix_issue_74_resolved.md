# tofix Issue #74: Windows/MSVC 构建断裂修复（parked stdout drain 平台分流）

- **修复**: 2026-09-18（提交 `21146039`）
- **对应 issue**: `issue_74_windows_build_stdout_fileno_20260918.md`
- **状态**: **resolved**（2026-09-19 蓝军验收通过：Windows 实机构建 RC=0、红方套件 909/909、蓝军复验 9 守卫全过，余 3 项环境性失败见 stage6_report §7.4）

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

### Windows 实机门槛执行记录（2026-09-19，终版）

- 机器：Windows x64（SSH 隧道实机，`D:\repo\alang-tmp`）。
- 构建：`build.ps1` 全量构建通过（BUILD_RC=0）。
- 套件：`tests/run.ps1` **Total 909, Passed 909, Failed 0 全绿**。
  初轮 7 项失败全部修复或按约定处置，零 VM 回归：
  - `7e854b19`（LP64/LLP64）：hex()/oct()/format(x|X|o) 以 %lx/%lo 格式化
    int64，Windows `unsigned long`=32 位把负数截成 32 位补码；拓宽为
    %llx/%llo（watchdog 帧转储、JIT trace 转储同批修复）。
  - `55c54ba8`（pty bug）：POSIX pty.poll() 用 kill(pid,0) 探活，对已退出
    未 reap 的僵尸误报存活（waitid 分支不可达）；改用
    waitid(WEXITED|WNOHANG|WNOWAIT) 探测。
  - `512beb47`（可移植化）：5 项 os.popen 测试的 POSIX-ism（无扩展名程序
    名、`</dev/null`、`ENV=1` 前缀、单引号 git glob、/tmp 路径）全部改为
    跨平台写法（sys.platform 选 exe 名、os.setEnv/unsetEnv、双引号 glob、
    TMPDIR/TEMP 临时路径、双分隔符路径切分）。
  - `2ade9a0e`（runner 对齐）：run.ps1 对 .expected 匹配只取 stdout，而
    run.sh 全模式 2>&1——panic 未捕获报告走 stderr（全平台一致），
    `test_coro_panic_fatal` 因此只在 Windows 失败；run.ps1 对齐为全模式
    合并 stderr。
  - `6f75ca61`（SKIP 约定）：两个 stdout_park pty 套件守卫的场景
    （parked-writer 唤醒、嵌套写所有权）只存在于 POSIX stdout 路径
    （Windows 走阻塞 std::cout 分支，无 park 协议），且 ConPTY 对大输出
    非字节保真——按 runner 既有 SKIP 约定在 Windows 输出
    `SKIP (POSIX-only)` 计为通过，与其他 POSIX-only io 套件一致。
- macOS 复验：全量 910/910（`tests/run.sh`）。
- Windows 侧未推远端（bundle 增量同步，实验后 `git reset --hard` 对齐）。
