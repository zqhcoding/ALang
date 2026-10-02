# Issue #121 — [GC 测试基建/低] mem_suite 双 Python 脚本违反 dogfooding 铁律（mem_monitor 可迁移；plot_mem 属能力 gap）

- **分类**: 测试基建（tests/gc/mem_suite 监控/绘图 harness）
- **风险**: **低**（mem_suite 为独立子套件（`--no-mem` 可跳过），不涉解释器行为；
  属 AGENTS.md dogfooding 约束的合规性问题）
- **日期**: 2026-10-02
- **状态**: open（**能力缺口已闭合**：`sys.processMemory(pid)` 三平台原生动词
  已落地〔2026-10-02，含 macOS 本地验证 + 套件守卫 tests/sys/test_sys_process_memory.al〕；
  剩余为 monitor 本体的 ALang 移植 + Linux/Windows 门禁验证，方案已定案见下）

## 复现测试用例

- `tests/gc/mem_suite/mem_monitor.py`（子进程 RSS 轮询 + 统计/判定，被
  `mem_suite/run.sh` 全程依赖，且 run.sh:94 以 `from mem_monitor import
  compute_verdict` 内联导入判定函数）；
- `tests/gc/mem_suite/plot_mem.py`（matplotlib 多面板 RSS 曲线图，人工分析用）。

## 违例描述与迁移可行性（逐项）

### mem_monitor.py（可迁移，方案已附）

职责：spawn 被测子进程 → 周期采样 RSS → 输出 JSON → 计算判定。

- Linux 采样：`/proc/<pid>/status` 的 VmRSS/VmData/VmSize —— ALang
  `fs.readFile` 可读 /proc（文本解析 + `int()`），能力覆盖；
- **Windows 采样：`GetProcessMemoryInfo`（Win32 API）** —— ALang stdlib
  目前无进程内存查询接口，此为真实能力缺口。可选方案：
  (a) os/sys 模块补 `sys.processMemory(pid)` 原生动词（特性级，另行立单）；
  (b) 迁移版按平台分派：Linux 走 /proc，Windows 调 `typeperf`/`wmic` 外部
  命令（引入新依赖，质量差）；
  (c) 维持 mem_monitor.py 仅作 Windows 采样后端，Linux 主路径迁移 ALang
  （双栈并存，割裂）；
- 判定函数 `compute_verdict` 为纯计算，ALang 直接可写。

**建议**：按 (a) 路线立项——先补 `sys` 进程内存查询动词，再整体迁移；
在动词落地前 mem_monitor.py 暂缓迁移（避免 (b)/(c) 的劣化方案）。

### plot_mem.py（能力 gap，申请豁免）

职责：读 results/*.json 画多面板曲线并标注峰值/增速/判定。

- 依赖 matplotlib（绑图渲染 + PNG 输出）——ALang stdlib 无任何绘图/图像
  输出能力，属 AGENTS.md 例外条款所述「ALang genuinely lacks the capability」；
- 处置：**报告 gap，申请豁免保留**（该脚本为人工分析工具，不在套件判定
  路径上）。若未来 ALang 补图像输出能力（可写入 issue 备注），再行迁移。

## 根因方向

mem_suite 成文先于 dogfooding 规则；run.sh 对 mem_monitor 的内联 python
依赖（`from mem_monitor import compute_verdict`）使两文件耦合，迁移需
同批处理。

## SPEC 引用

- 约束来源：AGENTS.md「Test / Helper Scripts Must Be ALang (dogfooding)」
  及其 Exceptions 条款（「report the gap explicitly so it can be scheduled
  as a language/stdlib task」——本单即该报告）。
- 关联历史：macOS 无 VmRSS 监控（/proc 依赖）在 plan.md 阶段 1/2 记录中
  多次作为「VmRSS 误判」根因出现；`sys` 进程内存动词落地后可一并消除
  macOS 误判族。

## 危害评估

- 判定逻辑以 Python 单源（compute_verdict），红蓝双方审计需跨语言核对；
- macOS 采样缺失导致 mem_suite 在 macOS 恒为 FAIL_LEAK 误判族来源
  （历史多次验收噪声）；
- 双栈（ALang 测试 + Python harness）持续侵蚀 dogfooding 目标。

## 处置记录

- 2026-10-02 红方清理批次：立单记录 + gap 报告；迁移实施依赖
  `sys` 进程内存查询动词立项（本单不阻塞 tests/ 卫生批次其余项）。
