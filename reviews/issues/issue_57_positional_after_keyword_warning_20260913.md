# Issue #57: 位置实参跟随关键字实参仅告警后静默致命（无错误消息、warning: 前缀）

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 审计方验收通过。见 `tofix_issue_57_resolved.md`）
- **严重度**: 低
- **类别**: 错误消息质量（#14 同族）× 解析器
- **发现途径**: 阶段 5 作用域/函数/控制流专项，kwargs 错误通道探针

## 现象

`f(b=2, 1)`（位置实参在关键字实参之后）的处置是：打印一条 warning 后程序以 rc=1
退出，且没有任何错误消息：

```
function Add(a, b) { return a + b }
r = Add(b=2, 1)
# 实测输出仅一行：
# <file>:3:13: warning: positional argument cannot follow keyword argument
# rc=1，无其它输出；try/catch 无法捕获（编译期）
```

SPEC §6.3.5 把它定性为编译错误。实现给的是 warning 级别的消息加致命退出，两者都
不到位：致命结果配了警告前缀（issue #14 已清理过同类 `warning:` 前缀误用），且
退出时缺少「这是错误」的明确陈述。

## 根因

- `lang/c/parser/parser.cc:625`：仅 `ss << "warning: positional argument cannot
  follow keyword argument"`；随后解析/编译流程终止进程，无配套 error 报告。

## SPEC 引用

- §6.3.5 关键字参数：「位置实参在关键字实参之后 → 编译错误」（L1997-2000 附近）；
  §27 错误格式基线（致命错误应带错误级消息）。

## 复现测试用例

- `tests/functions/test_positional_after_keyword.al` + `.expected`（守卫固定
  `EXIT_CODE=1` 加消息文本；当前 PASS，因为匹配模式同时覆盖 warning 文本与未来的
  error 文本，消息升级后守卫无需改动）

## 风险等级与危害

低。行为上（拒绝 + rc=1）与 SPEC 一致，纯粹是消息质量/一致性缺陷：CI 日志中一条
warning 伴随静默退出，极易被误读为「警告但继续运行」。

## 修复方案建议（审计方仅建议，不合入）

将 parser.cc:625 的告警升级为 `ReportError`（沿用 #14 批次的致命路径去前缀规则），
消息文本保持 `positional argument cannot follow keyword argument` 不变，守卫无需
改动。
