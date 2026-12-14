# Issue #121: [GC 测试基建/低] mem_suite 的两个 Python 脚本违反 dogfooding 规则（mem_monitor 可迁移；plot_mem 属能力缺口）

- **分类**: 测试基建（tests/gc/mem_suite 监控/绘图 harness）
- **风险**: **低**。mem_suite 是独立子套件，可用 `--no-mem` 跳过，不涉及解释器行为；
  这属于 AGENTS.md 的 dogfooding（测试与辅助脚本必须用 ALang 自身编写）约束的合规性问题
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-07 Windows 验证通过。mem_monitor.al 已写入仓库：采样使用
  `sys.processMemory(pid)` 三平台动词，`compute_verdict` 纯计算逐分支移植。等价验证
  对照 Python 参考实现，40/40 判定一致（含 5 组 ASan 分支合成用例），mem_suite 29/29
  全绿（run.ps1 实跑）。run.sh 去掉 `from mem_monitor import compute_verdict` 内联依赖，
  改为 `--recompute` 委派；mem_monitor.py 删除；plot_mem.py 依例外条款豁免维持
  （matplotlib 能力缺口）。Linux 验证随下次 Linux 全量套件复核）

## 复现测试用例

- `tests/gc/mem_suite/mem_monitor.py`：轮询子进程 RSS 并做统计与判定，被
  `mem_suite/run.sh` 全程依赖，且 run.sh:94 以 `from mem_monitor import
  compute_verdict` 内联导入判定函数；
- `tests/gc/mem_suite/plot_mem.py`：matplotlib 多面板 RSS 曲线图，供人工分析。

## 违例描述与迁移可行性（逐项）

### mem_monitor.py（可迁移，方案已附）

职责：spawn 被测子进程 → 周期采样 RSS → 输出 JSON → 计算判定。

- Linux 采样：读 `/proc/<pid>/status` 的 VmRSS/VmData/VmSize。ALang
  `fs.readFile` 可读 /proc（文本解析 + `int()`），能力覆盖；
- Windows 采样：`GetProcessMemoryInfo`（Win32 API）。ALang stdlib
  目前无进程内存查询接口，这是真实的能力缺口。可选方案：
  (a) os/sys 模块补 `sys.processMemory(pid)` 原生动词（特性级，另行立单）；
  (b) 迁移版按平台分派：Linux 走 /proc，Windows 调 `typeperf`/`wmic` 外部
  命令（引入新依赖，质量差）；
  (c) 维持 mem_monitor.py 仅作 Windows 采样后端，Linux 主路径迁移 ALang
  （双栈并存，割裂）；
- 判定函数 `compute_verdict` 是纯计算，ALang 可以直接实现。

**建议**：按 (a) 路线立项：先补 `sys` 进程内存查询动词，再整体迁移。
在动词实现完成前，mem_monitor.py 暂缓迁移，避免 (b)/(c) 的劣化方案。

### plot_mem.py（能力缺口，申请豁免）

职责：读 results/*.json 画多面板曲线并标注峰值/增速/判定。

- 依赖 matplotlib（绘图渲染 + PNG 输出）。ALang stdlib 无任何绘图与图像
  输出能力，属 AGENTS.md 例外条款所述「ALang genuinely lacks the capability」；
- 处置：**报告该能力缺口，申请豁免保留**（该脚本为人工分析工具，不在套件判定
  路径上）。若未来 ALang 补上图像输出能力（可写入 issue 备注），再行迁移。

## 根因方向

mem_suite 成文先于 dogfooding 规则；run.sh 对 mem_monitor 的内联 python
依赖（`from mem_monitor import compute_verdict`）使两文件耦合，迁移需
同批处理。

## SPEC 引用

- 约束来源：AGENTS.md「Test / Helper Scripts Must Be ALang (dogfooding)」
  及其 Exceptions 条款（「report the gap explicitly so it can be scheduled
  as a language/stdlib task」——本单即该报告）。
- 关联历史：macOS 无 VmRSS 监控（/proc 依赖），在 README.md 阶段 1/2 的记录中
  多次作为「VmRSS 误判」的根因出现；`sys` 进程内存动词实现完成后，可一并消除
  macOS 误判族。

## 危害评估

- 判定逻辑只有 Python 一个实现源（compute_verdict），红蓝双方审计需要跨语言核对；
- macOS 采样缺失，是 mem_suite 在 macOS 上始终被误判为 FAIL_LEAK 这一族误判的
  来源（历史上多次造成验收干扰）；
- 两套语言栈并存（ALang 测试 + Python harness），持续侵蚀 dogfooding 目标。

## 处置记录

- 2026-10-02 开发方清理批次：立单记录 + 缺口报告；迁移实施依赖
  `sys` 进程内存查询动词立项（本单不阻塞 tests/ 卫生批次其余项）。
- 2026-10-07 迁移实施：mem_monitor.al 写入仓库（pty.spawn 拉起被测进程 +
  sys.processMemory(pid) 周期采样 + compute_verdict 纯计算移植；JSON schema 与
  判定分支逐一对齐，含 RSS ramp、噪声下限、块均值漂移、ASan 堆字节斜率全部路径）。
  等价验证（一次性迁移验证，对照 Python 参考实现双算后删除）：results/ 全部
  40 份存量 JSON 重算判定，40/40 一致（其中 5 组为 ASan 分支合成用例，补齐
  存量数据无 ASan 覆盖的空白）；3 份存量判定与现行启发式不同，属预期内的陈旧。
  Windows 验证：mem_suite 29/29 全绿（run.ps1，ALang monitor 实跑）。
  run.sh（`--recompute` 委派替代内联 import）、run.ps1（monitor 换 .al）同步
  切换；mem_monitor.py 删除；plot_mem.py 豁免维持。
