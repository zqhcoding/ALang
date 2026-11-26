# Issue #232 — [sysmon/hygiene] watchdog 崩溃转储写入 CWD 相对路径 `al_watchdog_dump.log`，直接运行时污染仓库根目录，并发时互相覆盖

- **分类**: 运行时（sysmon watchdog × 崩溃现场证据的写入路径），设计缺陷/仓库卫生
- **风险**: **低中**（不涉及正确性；影响：污染仓库目录树、有误提交风险；多个进程在同一 CWD 下并发写转储时互相截断，导致崩溃现场证据丢失）
- **日期**: 2026-10-30
- **状态**: resolved（2026-10-30 当日修复：转储的写入位置迁移到共享 crash-dump 目录契约，文件名加 PID 后缀）
- **关联**: `ea594314`（test(harness): route suite children crash dumps to a suite-local dir——套件内已经做了路由，本问题是路由之外的直接运行路径）

## 修复（当日）

1. `crash_dump.cc` 的 `ResolveDumpDir` 从匿名命名空间提升为公开 API
   （在 `crash_dump.h` 声明；Windows 分支补了 stub，TEMP/TMP 保底），watchdog
   dump 与 crash dump 共享同一目录契约：`AL_CRASH_DUMP_DIR` 原样优先，
   否则用 `<TMPDIR|TEMP|/tmp>/alang_crash`。
2. `sysmon.cc` 新增 `WatchdogDumpWrite`：先 mkdir 建目录（POSIX `mkdir` /
   Windows `CreateDirectoryA`），再写入 `al_watchdog_dump_<pid>.log`（PID
   后缀消除并发时的互相覆盖）；SIGUSR1 诊断转储与 hang 中止转储两条路径统一接入，
   stderr 摘要同步打印新路径。
3. 三个断言 dump 位置的测试同步迁移到新契约
   （`test_co_safepoint_straggler_watchdog.al`、`test_co_safepoint_wait_point_storm.al`、
   `test_co_safepoint_wait_point_survives.al`）：预清理
   `al_watchdog_dump_*` → 运行 child → `fs.scandir` 定位本次转储 → 断言 →
   清理；两个负向用例以"扫描无残留文件"证明进程没有中止。
4. 套件 harness 的 CWD 清理块（run.sh / run.ps1 的 watchdog 类别）保留为
   无害保底处理（清理旧二进制残留）。

## 观测行为（实测）

- 仓库根目录出现未跟踪文件 `al_watchdog_dump.log`（2026-10-30 16:59 生成），内容为
   `test_co_safepoint_straggler_watchdog.al` 触发的 straggler（掉队协程）watchdog 转储（该测试按设计
   就会触发 watchdog dump）。套件内运行时转储被 harness 路由到 suite-local 目录；但从仓库
   根直接运行（开发/代理手工复现）时转储落在 CWD。
- 写入点是硬编码相对路径，没有环境变量可以覆盖：
  - `lang/c/vm/sysmon.cc` 两处 `std::fopen("al_watchdog_dump.log", "w")`
    （未中止的转储路径与 abort 转储路径各一处）。

## 影响

1. 直接运行会触发转储的测试或程序时，`al_watchdog_dump.log` 落在仓库根目录：产生未跟踪的
   垃圾文件、有误 `git add -A` 的风险，也构成对"runtime artifacts never committed"卫生约束的破坏诱因。
2. 同一 CWD 下两个及以上 ALang 进程同时触发 dump 时，`fopen(..., "w")` 会互相截断
   （后写者覆盖先写者）：并发复现或压测场景下崩溃现场证据丢失，而这个文件恰是崩溃
   现场排查唯一的书面产物（中止路径随后立即 `abort()`）。
3. 文件名不含 PID/时间戳，无法区分多次触发。

## 根因方向

转储的写入位置策略依赖调用方（测试 harness 先 chdir 到隔离目录），运行时自身没有确定性的
写入位置规则。

## 验证

- 三个 watchdog 测试单跑 PASS（straggler 的 dump 位置/内容断言、storm 与
  survives 的无残留断言）；
- 修复前现场：直接从仓库根运行就触发了同样的 CWD 污染（本工单登记的诱因），
  修复后 raw 文件不再出现在 CWD。

## 修复方向

- 写入路径应支持 `AL_DUMP_DIR`（或复用现有转储目录约定）环境变量覆盖，默认仍写到
  CWD 但文件名带 PID（`al_watchdog_dump_<pid>.log`），消除并发时的互相覆盖；
- 套件 harness 的路由改为设置该环境变量，替代 chdir，从而解除 harness 与目录的耦合。

## 复现命令

```
cd <checkout>
output/bin/al tests/coroutine/test_co_safepoint_straggler_watchdog.al
ls al_watchdog_dump.log   # 转储落在仓库根目录
```
