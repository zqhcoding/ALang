# Issue #232 — [sysmon/hygiene] watchdog 崩溃转储写入 CWD 相对路径 `al_watchdog_dump.log`，直接运行污染仓库根目录且并发互踩

- **分类**: 运行时（sysmon watchdog × 崩溃取证落地路径）——设计缺陷/卫生
- **风险**: **低中**（非正确性面；影响：仓库树污染与误提交风险、多进程同 CWD 并发时转储互相截断导致取证证据丢失）
- **日期**: 2026-10-30
- **状态**: **resolved（2026-10-30 当日修复：dump 落地迁移到共享 crash-dump 目录契约 + PID 后缀文件名）**
- **关联**: `ea594314`（test(harness): route suite children crash dumps to a suite-local dir——套件内已路由，本问题是路由之外的直接运行路径）

## 修复（当日）

1. `crash_dump.cc` 的 `ResolveDumpDir` 从匿名命名空间提升为公开 API
   （`crash_dump.h` 声明；Windows 分支补 stub：TEMP/TMP 兜底），watchdog
   dump 与 crash dump 共享同一目录契约：`AL_CRASH_DUMP_DIR` 原样优先，
   否则 `<TMPDIR|TEMP|/tmp>/alang_crash`。
2. `sysmon.cc` 新增 `WatchdogDumpWrite`：mkdir 建目录（POSIX `mkdir` /
   Windows `CreateDirectoryA`）+ 写入 `al_watchdog_dump_<pid>.log`（PID
   后缀消除并发互踩）；SIGUSR1 诊断转储与 hang 中止转储两条路径统一接入，
   stderr 摘要同步打印新路径。
3. 三个断言 dump 位置的测试同步迁移到新契约
   （`test_co_safepoint_straggler_watchdog.al`、`test_co_safepoint_wait_point_storm.al`、
   `test_co_safepoint_wait_point_survives.al`）：预清理
   `al_watchdog_dump_*` → 运行 child → `fs.scandir` 定位本次转储 → 断言 →
   清理；负向两例以"扫描无残留"证明未中止。
4. 套件 harness 的 CWD 清理块（run.sh / run.ps1 的 watchdog 类别）保留为
   无害兜底（旧二进制残留）。

## 观测行为（实测）

- 仓库根目录出现未跟踪文件 `al_watchdog_dump.log`（2026-10-30 16:59 生成），内容为
  `test_co_safepoint_straggler_watchdog.al` 触发的 straggler-watchdog 转储（该测试设计上
  就会触发 watchdog dump）。套件内运行时转储被 harness 路由到 suite-local 目录；但从仓库
  根直接运行（开发/代理手工复现）时转储落在 CWD。
- 写入点为硬编码相对路径，无环境变量覆盖：
  - `lang/c/vm/sysmon.cc` 两处 `std::fopen("al_watchdog_dump.log", "w")`
    （无中止转储路径与 abort 转储路径）。

## 影响

1. 直接运行触发转储的测试/程序时，`al_watchdog_dump.log` 落在仓库根目录：未跟踪垃圾、
   误 `git add -A` 风险、违反"runtime artifacts never committed"卫生约束的诱因。
2. 同一 CWD 下两个及以上 ALang 进程同时触发 dump 时，`fopen(..., "w")` 互相截断
   （后写者覆盖先写者）——并发复现/压测场景下取证证据丢失，而该文件恰是崩溃取证
   的唯一落地产物（中止路径随后立即 `abort()`）。
3. 文件名不含 PID/时间戳，无法区分多次触发。

## 根因方向

转储落地策略依赖调用方（测试 harness 先 chdir 到隔离目录），运行时自身没有确定性的
落地规则。

## 验证

- 三个 watchdog 测试单跑 PASS（straggler 的 dump 位置/内容断言、storm 与
  survives 的无残留断言）；
- 修复前现场：直接从仓库根运行触发了同样的 CWD 污染（本工单登记的诱因），
  修复后 raw 文件不再出现在 CWD。

## 修复方向

- 落地路径支持 `AL_DUMP_DIR`（或复用现有转储目录约定）环境变量覆盖，默认退化为
  CWD 但文件名带 PID（`al_watchdog_dump_<pid>.log`），消除并发互踩；
- 套件 harness 的路由改为设置该环境变量，替代 chdir（可移除 harness 的目录耦合）。

## 复现命令

```
cd <checkout>
output/bin/al tests/coroutine/test_co_safepoint_straggler_watchdog.al
ls al_watchdog_dump.log   # 转储落在仓库根目录
```
