# Issue #399: [scan·高] 扫描器缺口家族（符号导入丢能力/层级与 stdlib 不传递/exit.handler 与 terminal 缺席/词法致命 exit 0/NUL 截断）

- **分类**: CLI 能力扫描（清单非门控超集）
- **风险**: 高（按清单授权的宿主拿到不完整能力集，运行期 CapabilityError；或按"空清单"放行）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，修复提交 `c6d51cbb`，守卫四轮通过）。

## 家族清单

1. `import os.system as run2`：登记为 `run2 → os/system` 前缀 + 一条错误 native.load（"os/system" 永不匹配模块 id "os"）；`run2("cmd")` 的 run.spawn 不入清单（运行期门控判 os.system → run.spawn）。
2. 传递扫描只探测导入文件同目录的 `<last-segment>.al`：`import utils/helper`（真实文件 utils/helper.al）与 `import logging`（stdlib，含 fs 写操作）均不入清单。
3. `registerExitHandler`（exit.handler）与 `setRawMode/feedInput/readRaw`（terminal）是裸内置调用，扫描器裸调用集合只有 eval/exec：两类能力永不入清单。
4. 词法致命（未闭合字符串等）：吞掉 FrontendFatal 后仍打印清单且 exit 0（token 丢弃 → 空/部分清单）。
5. 扫描经 `Lexer(text.c_str())` 构造：源内 NUL 处截断（真实运行按文件行读不受影响）。

## 修复方向

符号导入按解析目标登记真实能力；传递扫描走完整模块解析（含搜索路径）；裸调用集合补 exit.handler/terminal 词表；词法致命 exit 非 0 + 清单带 incomplete 标记；扫描用长度感知输入。守卫：五形态清单内容断言（对照运行期门控判定为超集）。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。五形态全部修复，代码提交为 `c6d51cbb`。

1. 符号导入：扫描按解析器的 import 头形状解析（点分、斜杠层级、别名），登记符号所属的真实模块与能力（`import os.system as run2` 正确产出 run.spawn）；`native.load` 使用真实模块 id。
2. 传递扫描：层级导入与 stdlib 源模块沿完整搜索链解析（导入文件目录 → AL_MODULE_PATH → 解释器同目录 lib），支持子目录与 `..` 段；解析失败的 import 记为缺失不中断。
3. 裸调用词表：补 exit.handler（registerExitHandler）与 terminal（setRawMode/feedInput/readRaw）映射，直接调用与别名调用均经 MapSymbolCall 归一。
4. 词法致命：源文件经文件 lexer 读取，词法致命不再 exit 0——清单带 `"incomplete": true` 且进程 exit 1（rc 键控宿主不再按"无能力"放行）。
5. NUL 截断：扫描输入走长度感知文件 lexer，与运行时对 NUL 源的同形诊断一致。

验证：守卫 `tests/cli/test_capability_scan_gap_family.al`（五形态清单内容断言，对照运行期门控为超集）四轮全绿；`--only cli` 聚焦回归 8×3 全绿。
