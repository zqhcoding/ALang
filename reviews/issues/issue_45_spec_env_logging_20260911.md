# Issue #45: SPEC §24 环境变量/日志配置与 §12.4 stdlib logging 描述失实族

- **分类**：SPEC 一致性（环境变量 + stdlib/logging）
- **风险等级**：中低
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §E

## 现象（基线 `78cdcb41` 验证）

### §24 环境变量章
- `os.getEnv` 未设置实返 **void** 非 `""`（14245 行区段 @78cdcb41："返回字符串，未设置返回 \"\""）。实测 `type(x).name == "void"`、`x == void` 为 true；可用 `os.getEnv(name, default)` 指定默认值。
- 已存在但 §24 未记载的环境变量：`ALANG_DUMP_DIR`（crash minidump 目录，`lang/cli/main.cc`）、`AL_SCHED_DBG`（kqueue 调度调试，`lang/c/vm/event_loop.cc`）。
- 看门狗"每 `timeout/10` 毫秒唤醒并检查"（14016 行区段）：实现为 timeout/10 步进睡眠、**每约 timeout 毫秒才检查一次**（`watchdog.cc`），检测延迟最坏约 2×timeout。
- `AL_LOG_KEEP_DAYS` 清理范围（14216 行区段）："删除 `基名*.log` 中 mtime 早于阈值的文件"——实现与 §24.4.2 仅删 `基名.<纯数字>.<ext>` 形式（`logger.cc` `IsManagedLogName`），按 §24.4.6 字面会把 `基名foo.log` 纳入删除范围，内部不一致。
- §24.4.8 "多 DSO 场景（liblang 与 _py）各持一份日志单例"（14228 行区段）：与实现相反——日志核心编译进 liblang/lang.dll 并经 `LANG_LOG_API` 导出，`_py` 显式禁止链接第二份 common 对象以解析到同一实例（lang/py CMakeLists 佐证）。
- §24.1 `ALANG_NATIVE_CLASS_PATH` 引用 `main.cc:247` 行号过时（实际读取点漂移）。

### §12.4 stdlib/logging
- §12.4.1 注记（10788 行区段）："但 ALang 无强制私有访问限制，用户可直接通过类型名引用（如 `_StreamHandler`）"——**直接否定** §7.10/§12.1.10/§28.4 与实现：实测 `logging._StreamHandler()` → 编译错误 `cannot access private member '_StreamHandler' of module 'logging'`（`compiler.cc:7364` `IsPrivateAccess` 对导入命名空间 `_` 成员一律拦截）；`from logging import _StreamHandler` → module not found。
- basicConfig 默认格式与 `_Handler.format`（10824/10919 行区段）：`[name] LEVELNAME: message` 对**空名根日志器**已不成立——name 为空时省略 `[name] ` 前缀（`stdlib/logging.al` 2026-09-09 修复，AGENTS.md 有记载；实测根日志器输出 `WARNING: ...` 无前缀）。
- Logger 属性表 `level | int | NOTSET (0)`（10890 行区段）：对根日志器不成立——根默认 WARNING 且**预挂一个 StreamHandler**（实测 `getLogger("").level == 30`、`handlers().len == 1`）；非根默认 NOTSET 正确。根默认 handler 也使 `lastResort` 在 getLogger 链上实际不可达，SPEC 未提及。

## 复现

```bash
./output/bin/al -c 'import os
x = os.getEnv("ALANG_NO_SUCH_VAR_XYZ")
<: type(x).name'          # void（SPEC 称返回 ""）
./output/bin/al -c 'import logging
<: logging._StreamHandler'   # 编译错误：cannot access private member（§12.4.1 称可直接引用）
```

## 修复方案建议（供开发者合入）

1. §24.6 改"未设置返回 void（可用 default 参数指定默认值）"；补 `ALANG_DUMP_DIR`（`AL_SCHED_DBG` 可入调试开关注记）。
2. 看门狗改"每约 timeout 毫秒检查一次（内部以 timeout/10 步进睡眠以保证 Stop 及时）"；KEEP_DAYS 收紧为 `基名.<数字>.<扩展名>`；§24.4.8 改"单一共享日志实例（LANG_LOG_API 导出跨 DSO 解析）"；更新行号。
3. 删除/改写 10788 行区段私有注记为"`_` 前缀类名同样受私有访问限制，外部仅能通过 `logging.getLogger()` 等工厂函数获取实例"；10824/10919 补"根日志器（空名）省略 `[name] ` 前缀"；属性表注明"根日志器默认 WARNING 且预挂 StreamHandler；非根默认 NOTSET"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；私有访问主线（§7.10）归 #36
