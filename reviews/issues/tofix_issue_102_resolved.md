# tofix_issue_102: 裸匿名协程调用尾参数绑定

- **根因**: ParseCo 的裸匿名路径首版直接以空参数表 desugar（脱糖）启动字面量，调用尾 `(args)` 没有消费，参数静默丢失（体内 NameError）。
- **修复**: fb209b56：ParseCo 解析裸字面量后经 ParseCall 消费调用尾（含链式调用与空尾），无尾时保持零参立即启动。
- **审计方验收（2026-10-01）**:
  - 守卫 `tests/coroutine/test_co_anonymous_forms.al` PASS（多行体调用尾、同行、空尾、带括号形态，以及句柄契约、yield、def 别名、故障契约）。
  - 探针补充：位置实参、混合实参、调用尾后的属性链（`.result.len`）均正常绑定。
  - coroutine 全类别 PASS（含 select、spawn、park（挂起等待）、wedge（卡死）等压力用例）。
  - 验收发现并立案 #117：`co` 调用实参中的关键字实参（`co f(v=21)`，含裸匿名调用尾 `co function(v){...}(v=21)`）编译期报
    `keyword argument pair cannot be used as a standalone expression`。CompileCo 仅支持位置实参，属 co 一族的既有缺口
    （命名函数形态 `co Double(v=21)` 同现，非 fb209b56 引入）；普通调用 `f(v=21)` 与括号内联形态 `(function(v){...})(v=21)` 均正常。
- **状态**: resolved
