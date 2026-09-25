# tofix Issue #79: 未捕获异常顶层报告格式与 §18.1.6 契约漂移

- **修复**: 2026-09-24
- **对应 issue**: `issue_79_uncaught_report_format_drift_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

两个 launder 点 + 一个重复位置源：

1. 主派发循环未捕获时 `throw;` 原样上抛（className 为空、message 为
   ToString(value)）；报告层 `ReportException` 对空 className 不加前缀，
   但 slice 侧 `RuntimeError rethrowed` 兜底构造会把空 className 洗成
   "RuntimeError"（协程边界路径）。
2. Exception 值的 ToString 按 §18.1.4 含位置前缀，作为 message 进入
   ReportError 后与报告层自身位置布局重复。

修复（`lang/c/vm/vm.cc`）：

1. **报告层优先读原始 ExceptionInfo**（Run 顶层 catch）：thrown slot 为
   SlotException 时，直接用 `info->message/className/filename/lineno/
   colStart/colLen` 报告——根实例渲染 `<file>:<line>:<col>: <message>`
   （位置一次、无类名段），具体类实例渲染 `<...>: <类名>: <消息>`。
2. **协程 rethrow 不再洗名**：slice 末尾 rethrow 保留原 className
   （SystemExit 等类型名照旧；空 className 保持空）；裸原始值改设为值
   自身的类型名（GetSlotTypeStr），杜绝 "RuntimeError" 冒名。
3. `.result` 观测路径（ThrowCoroFault）的 RuntimeError 形态为既有钉测
   契约，保持不变。

## 守卫同步（tofix 流程内）

- `tests/error/test_uncaught_exc_instance_format.al` + `.expected`：由
  现状钉改写为契约钉（`:1:7: uncaught-root-probe` + caret 行，EXIT_CODE=1）。
- `tests/error/test_throw_error.expected` 按 issue 建议收紧锚点：
  `:3:7: unhandled error` + caret 行（行:列精确，子串匹配下旧
  `RuntimeError:` 形态无法再命中）。
- 其余四份 RuntimeError 前缀钉同步为去前缀形态：
  tests/error/test_return_in_catch_handler_leak.expected（`:46:9: fatal`
  + caret）、tests/io/test_exit_parked_fifo_uncaught.expected、
  tests/error/test_typed_catch_rethrow_span.expected（消息锚同时受
  #85 位置化影响）、tests/error/test_throw_dict_literal_compile.expected
  （补 `// EXIT_CODE=0`——run.sh 对无 EXIT_CODE 行的 .expected 默认
  期待 rc=1，原钉依赖此缺省值的形态一并修正）。
- `tests/error/test_typed_catch_rethrow_span.al/.expected`：typed-catch
  失配重抛的未捕获报告原钉在「重抛点（try 行）」；报告层改读原始
  ExceptionInfo 后，跨度回到**原始错误位置**（json.parse 行）——信息
  量更优且 caret 仍短（原始防泛滥契约不变），按新契约同步钉与注释。

## 语义定案说明（验收关注点）

裸原始值（`throw "str"`/`throw 404`）的未捕获报告定案为
`<file>:<line>:<col>: <原值>`（位置保留 + 无类名段）。issue 给出的两个
可接受形态中未选「类名取 type(e).name 的类型化形式」，理由：位置信息
对排错价值更高，而类名段对原始值无承载（type(e).name 可由用户自行
判断）。若所有者倾向类型化形式，改一行即可（报告层空 className 分支
设 GetSlotTypeStr(value)）。

## 验证记录（红方）

- 上述两守卫转正/收紧后通过；四形态手工对照：根实例（无前缀、位置
  一次）、裸 str/int（无 RuntimeError 冒名）、内部类型化错误
  （ZeroDivisionError 等渲染不变）。
- exception/error/coroutine 全目录 + SystemExit 退出码中继、panic、
  rethrow 保型、未观测 fault 延迟报告全绿。
