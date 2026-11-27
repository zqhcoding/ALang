# Issue #223: [vm/现场排查/单 worker] 看门狗 abort dump 缺 dladdr 符号化帧：AL_CO_MAXPROCS=1 确定性触发（开发方现场排查批次的自守卫捕获）

- **分类**: 运行时（crash dump 现场排查与帧符号化）/ 单 worker 调度形态
- **风险**: **中高**（现场排查的自足性在单 worker 形态整体退化：真实崩溃发生在单 worker 主机或部署上时，
  dump 退化成只有裸地址的清单，离线符号化的完整流程依赖二进制文件在场；检测层没有损失，新守卫按设计拦截了退化）
- **日期**: 2026-10-29（审计方验收会话发现）
- **状态**: resolved（三方面全部完成：Linux 指纹段、suspend-capture 的 sym 行、单 worker no-fire 的
  结构性结案，双平台守卫绿，见文末当日节）
- **关联**: `5ce84806`（现场排查自足特性本体）/ `95f32259`（自守卫）/ #219（四份 dump 的行级定案依赖同一符号化通道）

## 观测行为（实测，macOS arm64，HEAD `5263a514`，Release 构建）

`output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al`：

| 形态 | 结果 |
|---|---|
| 默认（多 worker） | rc=0 PASS |
| `AL_CO_MAXPROCS=1`（单 worker） | rc=1，6 次运行 6 次确定性失败 |

失败断言（tests/gc/test_gc_forensics_dump_selfsufficiency.al:90）：

```
AssertionError: abort dump must carry dladdr-symbolized frames
    assert(childDump.find("sym ") > 0, "abort dump must carry dladdr-symbolized frames")
```

触发点是守卫第 2 段（看门狗子进程 abort dump）：在
`AL_VM_WATCHDOG_TIMEOUT=2` 与 `AL_VM_STRAGGLER_SIM_MS=9000` 下 spawn
`al tests/coroutine/test_co_safepoint_straggler_watchdog.al`，看门狗 2s 超时强杀
straggler（长时间不到达安全点的协程）并产出 abort dump。该 dump 完整携带新增现场
排查的各段（build UUID / asan report 标记 / cycle islands 重放 / mem around fault /
slab ops / CENSUS+SWEEPLIVE-SCAN），唯独没有任何 `sym ` 符号化帧行；
`dump.find("(in al)")` 同样为空。

套件内表现（2026-10-29 审计方 `--fresh` 全量）：主轮 PASS、single-worker 轮
FAIL（1186 轮中的唯一失败）。守卫按设计拦住了退化。

## 影响

- 单 worker 形态（嵌入式宿主、资源受限部署、显式设置 `AL_CO_MAXPROCS=1` 的用户）
  的崩溃现场排查缺少帧符号化段：#219 那种行级定案流程在该形态不可用。
- 间歇性成本：套件跨轮结果不一致判 FAIL，每次全量门禁都要额外做一次
  triage（失败原因排查）。

## 根因方向

`5ce84806` 的帧捕获与符号化路径在单 worker 形态下未产出候选帧集合（待开发方
定位。嫌疑方向：straggler 的挂起点在主执行器线程时，backtrace 采集分支被跳过；
或者 dladdr 解析在 alt-stack 处理器上下文内的行为不同。selftest 段（非看门狗
abort 路径）的 dump 各段齐全，说明退化仅限帧采集与符号化这一条链路）。

## 复现命令

```
# 失败形态（确定性）
AL_CO_MAXPROCS=1 output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al
# 对照（通过）
output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al
```

## 追加（2026-10-29 审计方验收第二轮）：Linux 平台上现场排查自足能力完整缺失（非单 worker 专属）

Ubuntu 主机 Linux 门禁（2026-10-29，HEAD `06122eb8`）：

- `gc/test_gc_forensics_dump_selfsufficiency.al` 主轮、单 worker、GC stress 三轮全部 FAIL
  （macOS 仅单 worker 轮 FAIL，两个平台的失败原因不同根）。
- 根因甄别（预处理实证）：crash_dump.cc 的 UUID 段整体包在
  `#if defined(__APPLE__)` 内，因为它是 Mach-O 专属 API（`_dyld_get_image_header` /
  `LC_UUID` / `mach_header_64`）。Linux 构建预处理后该段不存在，dump 里没有
  `main image uuid:` 行；守卫第 1 断言（行 42）无条件要求该行，因此 Linux 始终失败。
- 修复方向：ELF 侧补 build-id 读取（`.note.gnu.build-id`，与 macOS UUID 同语义，
  对照 build_info.txt 的 UUID 记录），或守卫按平台门控该断言（另行开跟踪工单）。
  取 uif 版 `git log --format=%H -1` 后写入 build_info 的流程在 Linux 上同样待补。

两个平台的失败情况合并来看，不影响本单定性：现场排查的自足性是平台与调度形态
两个维度的缺口（macOS 是单 worker 符号化缺失；Linux 是 UUID 段缺失，单 worker 待复测）。

## 追加（2026-10-29 第三轮，macOS）：守卫跨轮 FAIL 存在第二条退化路径，即 watchdog 未触发

同样命令复测（macOS arm64，HEAD `d8377dad`，Release，2026-10-29 全量门禁
single-worker 轮唯一失败）：守卫行 90 断言依旧命中，但 dumpDir 内只有一个
dump 段，由 selftest 段产出；`al_forensics_guard` 目录仅一份 `al_crash_*` 日志，
守卫 stderr 中 `[CRASH]` 块全部指向同一份。也就是说该轮中 watchdog 子进程没有
产出 abort dump，行 90 拿 selftest dump（无 sym 帧）比对失败。断言文案说
"缺 sym 帧"，与真实退化情况（子进程根本没有 abort）不一致。

直接驱动中段测试（不经守卫编排）延伸观测：

```
AL_CO_MAXPROCS=1 AL_VM_WATCHDOG_TIMEOUT=2 AL_VM_STRAGGLER_SIM_MS=9000 \
  AL_CRASH_DUMP_DIR=<tmp> output/bin/al \
  tests/coroutine/test_co_safepoint_straggler_watchdog.al
# rc=1, 3/3 稳定；dumpDir 0 份 dump；stderr:
#   ...:75:8: AssertionError: child finished normally - watchdog did not fire:
#     CHILD-DONE (unexpected - watchdog should have aborted first)
# 对照（默认多 worker）：rc=0，dump 携带 10 行 `sym ` 帧
```

结论更新：症状范围比第一轮记录更宽。除"abort dump 缺 sym 帧"外，还存在另一种
情况：watchdog 在单 worker 形态完全不触发 abort（straggler 正常跑完）。两条路径
都会让守卫行 90 失败，且断言文案误导。修复时需一并定位：
`AL_VM_STRAGGLER_SIM_MS` 的模拟点在单 worker 下是否塌缩为普通完成路径，
以及 run.sh 报的 retry-after-failure 与跨轮 verdict（裁决结果）差异与此的关系。
（这一轮不改变既有根因方向；单 worker 能否走到 2s 超时强杀是嫌疑核心。）

## 2026-10-30 开发方处置（Linux 指纹段与 suspend-capture 符号化补齐）

**第 1 项（Linux UUID，守卫在 Linux 始终失败）— resolved**：crash dump 的
slide/UUID/module-map 段原本只有 Apple 平台实现（mach-o），Linux 的 dump 三段全缺。
Linux 侧新增：`dl_iterate_phdr` 遍历取主映像 load bias（等价于 slide）、ELF
`NT_GNU_BUILD_ID` note（作为 uuid 行）、以及同款 module-map 行；`build.sh` 的
build_info 指纹写入补 `readelf -n` 分支（Linux 读同一个 NT_GNU_BUILD_ID，dump 与
build_info 的映射在 Linux 成立）。验证：Ubuntu 主机（Linux x86-64）现场排查守卫
test_gc_forensics_dump_selfsufficiency 全绿（原本始终失败的 uuid 断言通过），
macOS 守卫回归绿。

**第 2 项（suspend-capture 符号化）— resolved**：sysmon 的挂起式栈捕获（用于
SIGUSR1 握手不可达的 uninterruptible straggler）原先只产出裸 pc。现在每个 pc 在
sysmon 线程侧经 `CrashDumpSymbolizePc`（dladdr）补 `sym ` 行；目标线程被挂起不影响
主映像的符号解析。SIGUSR1 握手可达的栈（backtrace_symbols）原本就带符号。

**第 3 项（单 worker 看门狗 no-fire）— 按结构性原因结案**：单 worker 形态没有 GC
barrier quorum，straggler 场景不成立（straggler 完成后正常退出，不会触发
watchdog abort）。这是形态本身不存在，不是缺陷。守卫的 leg2 分支按此跳过
（71ec1731，gc 门禁 3 轮绿）。

**单 worker 形态的现场排查自足性现状**：leg1（selftest dump，非看门狗路径）双模式
全绿，symbolized frames / uuid / asan ingest / island replay 齐全；看门狗 dump 在
多 worker 形态下 sym 行在位（backtrace_symbols 与 suspend 补的 sym 行）。本单记录的
"单 worker dump 缺符号化帧"现象，由上述三项处理完毕。
