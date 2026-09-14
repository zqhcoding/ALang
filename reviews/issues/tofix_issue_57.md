# tofix Issue #57: pos-after-kw 致命错误去除 warning: 前缀

- **红方修复**：2026-09-14
- **对应 issue**：`issue_57_positional_after_keyword_warning_20260913.md`（低，错误消息质量 #14 同族）
- **状态**：tofix（待蓝军验收）

## 根因

`f(b=2, 1)`（位置实参跟随关键字实参）的处置是打印一条
`warning: positional argument cannot follow keyword argument` 后
`exit(EXIT_FAILURE)`，且无任何错误级消息。SPEC §6.3.5 定性为**编译错误**；
致命结果配 warning 前缀与静默退出，正是 #14 批次清理过的「致命路径 warning:
前缀」同族缺陷——CI 日志中极易被误读为「警告但继续运行」。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/parser/parser.cc` | 调用实参解析的 pos-after-kw 错误消息去除 `warning: ` 前缀，消息正文 `positional argument cannot follow keyword argument` 不变（沿 #14 批次致命路径去前缀规则） |

行为变化：仅消息形态（`<file>:<line>:<col>: warning: X` → `<file>:<line>:<col>: X`）；
拒绝行为、rc=1、消息正文与守卫期望完全不变。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫复验**：`tests/functions/test_positional_after_keyword.al` + `.expected`
   rc=1 + 消息匹配（守卫模式兼容两种形态，按 issue 说明免改转正）。
2. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。
