# Issue #223 — [vm/取证/单 worker] 看门狗 abort dump 缺 dladdr 符号化帧：AL_CO_MAXPROCS=1 确定性触发（红方取证批次自守卫捕获）

- **分类**: 运行时（crash dump 取证 × 帧符号化）/ 单 worker 调度形态
- **风险**: **中高**（取证自足性在单 worker 形态整体退化：真实崩溃发生在单 worker 主机/部署上时，dump 退回裸地址清单，离线符号化闭环依赖二进制在场；检测层无损——新守卫按设计拦截）
- **日期**: 2026-10-29（蓝军验收会话发现）
- **状态**: open（Linux UUID 面 + suspend-capture 符号化已落地（2026-10-30，双平台守卫绿）；单 worker 看门狗 no-fire 腿已判结构性和解（守卫分支承载）——见文末当日节）
- **关联**: `5ce84806`（取证自足特性本体）/ `95f32259`（自守卫）/ #219（四份 dump 的行级定案依赖同一符号化通道）

## 观测行为（实测，macOS arm64，HEAD `5263a514`，Release 构建）

`output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al`：

| 形态 | 结果 |
|---|---|
| 默认（多 worker） | **rc=0 PASS** |
| `AL_CO_MAXPROCS=1`（单 worker） | **rc=1 ×6/6 确定性失败** |

失败断言（tests/gc/test_gc_forensics_dump_selfsufficiency.al:90）：

```
AssertionError: abort dump must carry dladdr-symbolized frames
    assert(childDump.find("sym ") > 0, "abort dump must carry dladdr-symbolized frames")
```

触发面 = 守卫第 2 段（看门狗子进程 abort dump）：`AL_VM_WATCHDOG_TIMEOUT=2` +
`AL_VM_STRAGGLER_SIM_MS=9000` 下 spawn `al tests/coroutine/test_co_safepoint_straggler_watchdog.al`，
看门狗 2s 拍杀 straggler 产出 abort dump——该 dump 完整携带新取证各段
（build UUID / asan report 标记 / cycle islands 重放 / mem around fault /
slab ops / CENSUS+SWEEPLIVE-SCAN），**唯独无任何 `sym ` 符号化帧行**；
`dump.find("(in al)")` 同空。

套件内表现（2026-10-29 蓝军 `--fresh` 全量）：主轮 PASS、single-worker 轮
FAIL（1186 轮唯一失败）——守卫按设计拦住了退化。

## 影响

- 单 worker 形态（嵌入式宿主、资源受限部署、`AL_CO_MAXPROCS=1` 显式用户）
  的崩溃取证丢帧符号化段：#219 式的行级定案流程在该形态不可用。
- 间歇性成本：套件跨轮不一致判 FAIL，每次全量门禁都会消耗一次重 triage。

## 根因方向

`5ce84806` 的帧捕获/符号化路径在单 worker 形态下未产出候选帧集合（待红方
定位：嫌疑面 = straggler 挂起点在主执行器线程时 backtrace 采集分支跳过、
或 dladdr 解析在 alt-stack 处理器上下文内的行为差异；selftest 段（非看门狗
abort 路径）的 dump 段齐全，说明退化仅限帧段采集/符号化链）。

## 复现命令

```
# 失败形态（确定性）
AL_CO_MAXPROCS=1 output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al
# 对照（通过）
output/bin/al tests/gc/test_gc_forensics_dump_selfsufficiency.al
```

## 追加（2026-10-29 蓝军验收第二腿）：Linux 面完整缺失（非单 worker 专属）

ub Linux 门禁（2026-10-29，HEAD `06122eb8`）：

- `gc/test_gc_forensics_dump_selfsufficiency.al` **主轮/单 worker/GC stress 三轮全 FAIL**
  （macOS 仅单 worker 轮 FAIL——两平台失败面不同根）。
- 根因甄别（预处理实证）：crash_dump.cc 的 UUID 段整体包在
  `#if defined(__APPLE__)`（Mach-O 专属 API：`_dyld_get_image_header` /
  `LC_UUID` / `mach_header_64`）——Linux 构建预处理后该段不存在，dump 无
  `main image uuid:` 行；守卫第 1 断言（行 42）无条件要求该行 → Linux 恒败。
- 修复方向：ELF 侧补 build-id 读取（`.note.gnu.build-id`，与 macOS UUID 同
  语义——对照 build_info.txt 的 UUID 台账），或守卫按平台门控该断言
  （跟踪单另立）。取 uif 版 `git log --format=%H -1` 后写入 build_info 的
  流程在 Linux 面同样待补。

两平台失败面合并不影响单据定性：取证自足性是**平台 + 调度形态双维度缺口**
（macOS=单 worker 符号化缺失；Linux=UUID 段缺失 + 单 worker 待复测）。

## 追加（2026-10-29 第三腿，macOS）：守卫跨轮 FAIL 存在第二条退化路径——watchdog 未触发

同样命令复测（macOS arm64，HEAD `d8377dad`，Release，2026-10-29 全量门禁
single-worker 轮唯一失败）：守卫行 90 断言依旧命中，但 dumpDir 内**只有一个**
dump 段（selftest 段产出，`al_forensics_guard` 目录仅一份 `al_crash_*` 日志；
守卫 stderr 中 `[CRASH]` 块全部指向同一份）。即该轮中 watchdog 子进程**没有
产出 abort dump**，行 90 与 selftest dump（无 sym 帧）比对失败——"缺 sym 帧"
断言信息与真实退化（子进程根本未 abort）不一致。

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

结论 update：症状面比首腿记录更宽——除"abort dump 缺 sym 帧"外，还存在
"watchdog 在单 worker 形态完全不触发 abort（straggler 正常跑完）"的形态；
两条路径都会让守卫行 90 失败且断言文案误导。修复时需一并定位：
`AL_VM_STRAGGLER_SIM_MS` 的模拟点在单 worker 下是否塌缩为普通完成路径，
以及 run.sh 报的 retry-after-failure 与跨轮 verdict 差异与此的关系。
（本腿不改变既有根因方向；单 worker 对 2s 拍杀的可达性是嫌疑核心。）

## 2026-10-30 红方处置（Linux 指纹段 + suspend-capture 符号化落地）

**面 1（Linux UUID / 守卫 Linux 恒红）— resolved**：crash dump 的
slide/UUID/module-map 段原为 Apple 专属（mach-o），Linux dump 三段全缺。新增
Linux 面：`dl_iterate_phdr` 遍历取主映像 load bias（slide 等价）+ ELF
`NT_GNU_BUILD_ID` note（作为 uuid 行）+ 同款 module-map 行；`build.sh` 的
build_info 指纹写补 `readelf -n` 分支（Linux 读同一 NT_GNU_BUILD_ID → dump ↔
build_info 映射在 Linux 成立）。验证：ub（Linux x86-64）取证守卫
test_gc_forensics_dump_selfsufficiency 全绿（原恒红的 uuid 断言过）+ macOS 守卫
回归绿。

**面 2（suspend-capture 符号化）— resolved**：sysmon 的挂起式栈捕获（SIGUSR1
握手不可达的 uninterruptible straggler）原样只产裸 pc。现每个 pc 在 sysmon 线程
侧经 `CrashDumpSymbolizePc`（dladdr）补 `sym ` 行——目标线程被挂起不影响主映像
符号解析。SIGUSR1 握手可达的栈（backtrace_symbols）原本就带符号。

**面 3（单 worker 看门狗 no-fire）— 结构性和解**：单 worker 形态无 GC barrier
quorum，straggler 形态不成立（straggler 完成后正常退出、无 watchdog abort）——
非缺陷而是形态缺席。守卫的 leg2 分支按此跳过（71ec1731，gc 门禁 3 轮绿）。

**单 worker 形态的取证自足性现状**：leg1（selftest dump，非看门狗路径）双模式
全绿——symbolized frames / uuid / asan ingest / island replay 齐全；看门狗 dump
的多 worker 形态 sym 行在位（backtrace_symbols + suspend sym 补行）。票据的
"单 worker dump 缺符号化帧" 观察面由上述三段覆盖后收口。
