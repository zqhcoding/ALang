# tofix_issue_179 — 原生模块恢复错误路径泄漏 async ctx（throw 绕过释放，pty/os/fs 六站点）

- **根因**:
  原生函数经 `CoroBlockWithCleanup` 停靠后，在恢复分支（`api->resumeContext != nullptr`）
  收取结果。当 worker 记录了错误（`ctx->errorMsg`）或结果不合法时，恢复分支先
  `Throw*` 再依赖函数尾部的 `*AsyncContextFree(ctx)` 释放——Throw* 家族以 C++ 异常
  穿越调用末扫除（`#63` 既有定性：throw 路径绕过 CleanupUnconsumedArgs），异常展开后
  尾部释放不可达 → 每次失败泄漏 ctx（calloc）+ errorMsg（strdup）。
  `e77e2731` 新增的 Windows `PtyReadBytes` 已按 AGENTS.md 纪律实现正确修法，
  同族旧站点未同步。
- **修复**（2026-10-13）:
  统一收口为既有正面范式：消息拷入 `std::string` → `*AsyncContextFree(ctx)` 先于
  throw → 尾部 return 保留为不可达防御。六站点：
  1. `modules/pty/pty_adapter.cc` `PtyRead`（单内站点 1）；
  2. `modules/pty/pty_adapter.cc` `PtyReadBytes`（单内站点 2）；
  3. `modules/pty/pty_adapter_win.cc` `PtyRead`（单内站点 3，ThrowError 版本）；
  4. `modules/os/os_adapter.cc` `OsSystem`（同族扫查新增；同文件 `OsPopen` 已是正确范式）；
  5. `modules/fs/fs_adapter.cc` `FsWriteFile` partial-write 分支（变体：errorMsg 为空时
     throw 使尾部 free 不可达）；
  6. `modules/fs/fs_adapter.cc` `FsCopy` I/O-error 分支（同型变体）。
  其余 resumeContext 恢复分支全量扫查无残余（fs readFile/readBytes、http、socket、
  signal、time 均已先释放后抛出）。
- **守卫**:
  C++ UT `tests/ut/resume_free/`（POSIX-only，Windows 打印 SKIP）：桩 `LangModuleApi`
  直接驱动六站点恢复分支（错误 / 成功 / 空结果三分支），断言异常消息保真 + ctx 分配块
  已释放（ASan freed-chunk poison 态判定，免解引用；macOS LSan 不受支持故不采用）。
  红/绿双验：树外 scratch 变体（漏 free）→ FAIL exit 1；修复版 → 全绿 exit 0。
- **验证**:
  - `tests/run.sh --only pty --with-suites --no-spec`：UT 面（含 resume_free）全绿。
  - `tests/run.sh --only pty,fs,os,coroutine`：三轮 210/210、210/210、154/154 全绿。
  - Windows 臂（站点 3）同型镜像 + 待 Windows 实机套件轮复核（同 #178 处置模式）。
- **状态**: resolved（2026-10-13）
