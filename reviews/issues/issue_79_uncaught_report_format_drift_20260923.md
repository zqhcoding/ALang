# Issue #79 — 未捕获异常顶层报告格式与 §18.1.6 契约漂移

- **分类**: VM 诊断 / SPEC 一致性
- **风险**: 低-中
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/error/test_uncaught_exc_instance_format.al` + `.expected` — **现状钉**（PASS，钉当前形态；修复后按 tofix 流程重写模式）。
- 手工对照：`throw "raw-str-boom"` / `throw 404` / `throw Exception("x")` / `throw [1,2]` 四个未捕获脚本的顶层输出。

## 现象（对照 SPEC §18.1.6 表格）

| 抛出形态 | SPEC §18.1.6 | 实际输出 |
|---|---|---|
| `Exception` 根实例 | `<file>:<line>:<col>: <message>`（位置一次，无类名段） | `RuntimeError: <file>:<line>:<col>: <file>:<line>:<col>: <message>`——`RuntimeError:` 前缀 + 位置重复两次 |
| 用户原始值（str/int） | 表格行 3：裸值无位置前缀；未捕获段允许类型化形式，但类名不应是 RuntimeError（`type(e).name == "str"`） | `RuntimeError: <原值>` + 位置前缀 |
| 具体类实例 | `<file>:<line>:<col>: <类名>: <message>` | 合规 |

## 源码证据

- `lang/c/vm/vm.cc` 主协程未捕获路径（RunCoroSlice/RunCoroUntilDone fault 包装，约 20004-20014）：className 为空时兜底 `"RuntimeError"`（`hf->faultClassName = … : "RuntimeError"`），裸值与 Exception 根实例的「无类名」区分在报告层丢失。
- `lang/c/vm/vm.cc:6580` 报告点原样传 `ex.className()`；`lang/common/common.h:243-250` `ReportException` 仅对 `className.empty() || == "Exception"` 省前缀——到达时 className 已被兜底污染。
- 位置重复：ExceptionInfo 的 `ToString`（§18.1.4 默认格式含位置）作为 message 进入 `ReportError`（自身再加位置布局）。
- 既有守卫弱化：`tests/error/test_throw_error.expected` 钉的是裸 `unhandled error`，但 run.sh 的 .expected 匹配是子串 `grep -qF`，`RuntimeError: unhandled error` 同样命中——原始契约漂移无法被察觉。

## 危害

- 未捕获报告与 SPEC §18.1.6 表格冲突；`RuntimeError:` 前缀误导用户以为是自己代码抛的 RuntimeError；位置重复增加噪音。
- 弱匹配使该类漂移不可回归检测。

## 修复建议

未捕获报告层保留「原始抛出形态」信息（ExceptionInfo 或 raw slot 一直都在 thrownValue_ 中）：Exception 根实例 → 无类名段、位置一次；裸值 → 按表格行 3 或定案「类型化形式但类名取 type(e).name」。同提交收紧 `test_throw_error.expected`（可加更长锚点行）并重写本 issue 的现状钉。
