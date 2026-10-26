#211 — [vm/perf] Linux x86_64 解释执行速度崩溃：裸整数循环 ~1.25μs/迭代（M4 macOS 同树 56ns，22× 差距）；benchmark 自身超时中止，权威泄漏门禁平台运行时长膨胀 ~20×

- **类别**：VM 执行性能（解释器分发热路径）/ 平台（Linux x86_64）
- **风险**：**高**（Linux 是权威泄漏门禁（LSan）平台：全量语料运行时长膨胀 ~20×，benchmark 门禁因 harness 内部超时直接中止；本机为 baselines Machine 1（9800X3D），单核性能不应落后 M4，更不应落后 22×）
- **日期**：2026-10-26
- **状态**：open（红方 Linux 验证会话发现；未定位根因，非本批修复提交引入——macOS 同树 A/B 无回归）

## 观测行为（实测，HEAD 82bbfc4d，Release -O3 构建）

最小复现（10M 次裸整数循环，纯解释执行——两平台 `--jit-dump` 均 0 trace，
顶层面板循环不走 JIT）：

| 平台 | 构建 | 10M 迭代耗时 | 每迭代 |
|---|---|---|---|
| M4 macOS（同树 82bbfc4d） | Release -O3 (clang) | 0.56s | 56ns |
| M1 Linux（9800X3D 4.7GHz，gcc 15.2） | Release -O3 (gcc) | 12.5s | 1.25μs |

线性缩放验证（M1）：10M=12.5s / 20M=25.0s（~1.25μs/迭代线性）；50M ≈ 62s。
对照基线机规格（8C/16T 5.27GHz 标称），1.25μs/迭代的解释分发速度病态——
相当于每条 VM 指令 ~200ns+。

已排除因素：
- **本批修复提交（88f872a6..82bbfc4d）**：macOS 同树 A/B（07fa2319 vs 82bbfc4d）
  均 0.564s——六提交零回归；裸循环不触及 GC/park/coro 路径。
- **机器负载**：load average 0.52（空闲）；strace -c 全程 5s 仅 ~19k syscall
  （无 SIGURG 风暴 / 无 tgkill）。
- **绑核/NUMA**：taskset core 0 与 core 8 均 ~12.5s；无 cgroup cpu.max 限额。
- **构建配置**：CMakeCache 确认 Release / -O3 -DNDEBUG / 无 ASan/TSan。

连带影响（实测）：`benchmark/run.sh --al-only --c-only` 在校验阶段
datastruct/dict_get_set 的 ALang 运行超出单例超时（run.sh `set -e`，
`timeout_run` 124 → 脚本中止 rc=124）——benchmark 门禁在 M1 不可用。
`tests/gc/mem_suite/src/mem_control.al`（50M 空循环）需 ~62s（默认 60s 人工
超时即"挂起"假象，实为慢而非死锁）。

## 根因方向

1. **gcc 15.2 代码生成 × 分发循环**（首要嫌疑）：M1 自 2026-07-21 基线后无
   benchmark 记录；期间工具链或系统升级（当前 g++ 15.2.0 / 内核 7.0.0）可能
   引入分发循环（instruction_switch.inc 计算.goto / 间接跳转）的代码生成病态。
   需要：固定工具链 bisect（gcc 13 vs 15.2 各构建一次）+ perf 采样（当前内核
   perf_event_paranoid 限制 perf record，需放开后采集）。
2. 次要方向：10-21..10-25 批次中 Linux 特有路径（原生等待点包装、信号交互）
   的每指令开销——但 macOS 同树无回归且裸循环不涉等待点，可能性低。

## 复现

```bash
# <checkout>（M1 Linux）Release 构建：
printf 'i = 0\nwhile i < 10000000 {\n  i = i + 1\n}\n<: "done\\n"\n' > /tmp/p10m.al
time output/bin/al /tmp/p10m.al          # 实测 ~12.5s（M4 macOS 同树 ~0.56s）
output/bin/al --jit-dump /tmp/p10m.al 2>&1 | grep -c trace   # 0（解释执行）
# benchmark 自止：
bash benchmark/run.sh --al-only --c-only  # 校验阶段 dict_get_set 超时中止 rc=124
```

## 关联

- 阻塞：M1 上的一切时长敏感验证（LSan 泄漏门禁、benchmark 回归、#202 的
  ASan 线性判据复测）；不阻塞功能正确性验证（结论仍有效，仅时长膨胀）。
- 与 #202（ASan 热路径）同域不同面：#202 是 ASan 构建的超线性，本单是
  Release 构建的常数级 ~22×。
