# Issue #399: [scan·高] 扫描器缺口家族（符号导入丢能力/层级与 stdlib 不传递/exit.handler 与 terminal 缺席/词法致命 exit 0/NUL 截断）

- **分类**: CLI 能力扫描（清单非门控超集）
- **风险**: 高（按清单授权的宿主拿到不完整能力集，运行期 CapabilityError；或按"空清单"放行）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P4 批次）

## 家族清单

1. `import os.system as run2`：登记为 `run2 → os/system` 前缀 + 一条错误 native.load（"os/system" 永不匹配模块 id "os"）；`run2("cmd")` 的 run.spawn 不入清单（运行期门控判 os.system → run.spawn）。
2. 传递扫描只探测导入文件同目录的 `<last-segment>.al`：`import utils/helper`（真实文件 utils/helper.al）与 `import logging`（stdlib，含 fs 写操作）均不入清单。
3. `registerExitHandler`（exit.handler）与 `setRawMode/feedInput/readRaw`（terminal）是裸内置调用，扫描器裸调用集合只有 eval/exec：两类能力永不入清单。
4. 词法致命（未闭合字符串等）：吞掉 FrontendFatal 后仍打印清单且 exit 0（token 丢弃 → 空/部分清单）。
5. 扫描经 `Lexer(text.c_str())` 构造：源内 NUL 处截断（真实运行按文件行读不受影响）。

## 修复方向

符号导入按解析目标登记真实能力；传递扫描走完整模块解析（含搜索路径）；裸调用集合补 exit.handler/terminal 词表；词法致命 exit 非 0 + 清单带 incomplete 标记；扫描用长度感知输入。守卫：五形态清单内容断言（对照运行期门控判定为超集）。
