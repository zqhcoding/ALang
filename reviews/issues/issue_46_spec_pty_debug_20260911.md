# Issue #46: SPEC pty/debug 模块：Windows 未注册方法、read 上限差 1、编号倒置与占位引用

- **分类**：SPEC 一致性（原生模块 pty/debug）
- **风险等级**：中
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项处理完成；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §E

## 现象（基线 `78cdcb41` 验证）

### pty
- Windows 未注册 `fileno` 与 `readBytes`：SPEC（10143 行区段 @78cdcb41）称 `pty:fileno() -> int — 返回 master fd（POSIX）或 INVALID_HANDLE（Windows）`；方法表（10025–10031 行区段）未限定平台地列出 `pty:readBytes(timeoutMs)`。实现：`modules/pty/pty_adapter_win.cc` 的 `RegisterObjectMethod` 完整清单为 write/read/poll/pid/wait/kill/close/setSize/getSize/__finalize，其中没有 fileno，也没有 readBytes（POSIX 侧存在）。在 Windows 上调用会得到"未知方法"错误，不会返回 INVALID_HANDLE。（待验证项：无 Windows 运行环境，但注册表为静态穷举，代码路径无歧义。）
- read 单次上限：SPEC"单次最多 65536 字节"（10102 行区段）；实现 `kPtyBufSize = 65536`，但 `read(masterFd, buf, sizeof(buf) - 1)` 单次最多只读 65535 字节。
- 对象方法表双表头叠置（10025–10028 行区段）：第一个空表（| 方法 | 签名 |）无数据行，紧跟第二套三列表头。
- 占位引用（9973 行区段）："PTY 对象，支持 §12.3.11.x 方法"。SPEC 中不存在任何 `12.3.11.x` 标题。
- 用例 2 `time.sleep(100)` 是旧的毫秒语义（应为 `time.sleep(0.1)`），与 #44 同批处理。

### debug / 结构
- §12.3.14（命令行参数，10361 行区段）的物理位置在 §12.3.13（debug 模块，10497 行区段）之前，编号与位置倒序（交叉引用目标存在，不是死链，但编号与位置不一致）。
- §12.3.13 debug 模块 `printExpr`/断点键名等与实现核对一致；`debug.where`/`sys.frame` 两组帧字段表各自与实现精确对应，无矛盾（审计核实项，不计问题）。

## 复现

```bash
# Windows 侧（无 POSIX 环境）静态证据：
grep -n "fileno\|readBytes" modules/pty/pty_adapter_win.cc   # 零命中
grep -n "fileno\|readBytes" modules/pty/pty_adapter.cc       # POSIX 侧存在
grep -n "sizeof(buf) - 1" modules/pty/pty_adapter.cc          # 65536-1=65535
```

## 修复方案建议（供开发者合入）

1. 在方法表的 `fileno` 行标注"仅 POSIX"（或补齐 Windows 注册，功能决策另立单）。
2. 上限改 65535；删除第一个空表头；占位引用改"支持下文所列 PTY 对象方法"。
3. §12.3.13/§12.3.14 对调位置或重排编号。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；`time.sleep` 单位归 #44；编号倒置与 #44 重复提及处合并处理
