# Issue #44: SPEC time/os/sys 模块与命令行参数的多处描述失实

- **分类**：SPEC 一致性（原生模块 time/os/sys + CLI 参数）
- **风险等级**：中
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项完成；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §E

## 现象（基线 `78cdcb41` 验证）

### time / os
- pty 示例 `time.sleep(100)`（10006 行区段 @78cdcb41）：按现行"单位统一为秒"规则将挂起 100 秒；系旧 int=毫秒语义残留，本意应为 `time.sleep(0.1)`（`modules/time/time_adapter.cc` 注释自证）。
- `os.popen` ProcessError 触发条件"popen() 失败**或子进程异常退出**"（9379 行区段）与同节"命令不存在：shell 返非零退出码…stdout 为空 → popen 返 \"\""互斥；实现仅 spawn 失败抛 ProcessError，退出状态从不触发。且 ValueError ".position" 实测始终为 -1（流式读取无字节位置）。
- `os.getTermSize` 用例注释"通常 80x24（**非 TTY**）或 120x40"（9551–9561 行区段）与同节"非 TTY：抛 OSError（不伪造默认尺寸）"及实现矛盾。
- `os.uname` "异常"小节格式错乱（9481–9483 行区段）：混入"无参数"等非异常 bullet；实现失败返空 dict 应移入行为段。
- `os.chmod` Windows 边界表内两说（9617–9621 行区段）：异常表"Windows 不支持"（正确，与实现一致）vs 边界情形"仅支持设置只读位"（陈旧）。
- `os.ppid` "返回值 int（始终 > 0）"（9505 行区段）：Windows 失败回退 -1（`os_adapter.cc`）。
- `os.sleep` "等同于 time.sleep(seconds)"（9664–9695 行区段）：实为镜像复制而非调用，协程路径毫秒截断无舍入、无 `sleep(0)` 不让出短路、无 >49.7 天 fallback——极端值语义可观测分歧（如协程中 `os.sleep(1e8)` 回绕约 14 天）。

### sys / 命令行参数
- `--` 分隔符规则过宽（10412 行区段 §12.3.14 与 14311/14319 行区段 §25.4）："不出现在 argv 中（由 CLI 层消费）"仅对**解释器区边界**（紧邻脚本名前）成立；实测 `al a.al --verbose -- --log x` → argv 含 `--`。opts 侧跳过 `--` 的规则行（10436 行区段）正确。
- `sys.argv[0]` "脚本文件名（命令行中给出的路径）"（10409 行区段）：实为规范化绝对路径（`lang/cli/main.cc` `fs::canonical`；实测 /tmp 相对执行得到绝对路径）。
- §25.4 简化规则丢掉"值不得以 `-` 开头"限定：按字面 `--key -5` 会预期 `{"key":"-5"}`，实现/§12.3.14.3 为 `{"key": true}`（`module_api.cc` 下一参数须非 `-` 开头才作值）。
- 错字：10446 行区段"**廒**除参数的 `--` 前缀"应为"去除"。
- §12.3.14 与 §12.3.13 物理倒序（编号 14 在 13 之前出现；交叉引用目标存在，非死链，但编号与位置不一致）。

## 复现

```bash
printf 'import sys\n<: sys.argv\n' > /tmp/argv.al
./output/bin/al /tmp/argv.al --verbose -- --log x --count=3 pos
# argv 含 "--"（SPEC 称 -- 不出现在 argv 中）；argv[0] 为规范化绝对路径
```

## 修复方案建议（供开发者合入）

1. pty 示例 `time.sleep(100)` → `time.sleep(0.1)`；popen ProcessError 改"启动失败；子进程非零退出/信号终止不抛错"，`.position` 注明始终为 -1。
2. getTermSize 删"（非 TTY）"分支注释；uname 异常块整理；chmod Windows 统一为"抛 OSError"；ppid/os.sleep 补限定。
3. `--` 规则两处限定为"脚本名紧邻处/解释器区的 `--` 被消费；脚本参数中间的 `--` 保留在 argv、仅不进入 opts"；argv[0] 改"规范化绝对路径"；§25.4 补"下一参数以 `-` 开头时按布尔标志处理"。
4. 改错字；12.3.13/14 对调或重排编号。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；pty 对象细节归 #46；环境变量章归 #45
