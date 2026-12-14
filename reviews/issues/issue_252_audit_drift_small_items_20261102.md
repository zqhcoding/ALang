# Issue #252: [audit/归并] SPEC 复核 2026-11-02 发现的实现侧小项清单

- **类目**：多项归并（编译器/VM/模块 API 小缺陷与语义缺口）
- **风险**：低—中
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 审计方验收通过：tofix_issue_252 逐项守卫随双轮套件全绿。状态行 2026-11-16 审计对齐）
- **复验**：2026-11-02 在最新构建上逐项复验，10 项全部仍存在：1 dict 点写丢失、
  2 subn 缺失（AttributeError）、3 json() 无 import 返 void、4 `>:` 引号分支
  主路径失效（ValueError: invalid input for int type）、5 ignore=replace、
  6 signal 消息引用 EnableSignals、7 kwarg 重复报 warning: 前缀且 exit 1、
  8 命名函数字面量入实参表解析拒绝、9 linspace 非整数返 ValueError、
  10 http timeout 非数值静默用默认。

2026-11-02 全量 SPEC 复核（10 簇并行审计）中确认、单项不足以独立立单的
实现侧问题归并于此。每项含复现要点与根因方向。逐项修复时各自提交，并在
本单勾销。

## 1. dict 点号赋值静默丢失（VM）

```al
d = {"k": 2}
d.k = 6        # 无错误，d 仍为 {k: 2}
d.k *= 3       # 同样无效
```

点号读（`d.k`）、下标写、类实例属性写均正常。方向：属性存储路径对 dict
应等效写入（等价 `put`）或给出指导性错误，禁止静默丢弃。

## 2. `RegexObject.subn` 未注册（re 模块）

SPEC 曾列出 `r.subn(repl, text)`；`re.compile` 只注册 7 个方法
（`re_adapter.cc:729-735`），调用报 AttributeError。方向：补注册
（包一层 `DoSubstitute` 返回 `[str, int]`）或从 API 永久移除。

## 3. `Response.json()` 依赖用户先 `import json`（http 模块）

```al
import http
r = http.get("http://127.0.0.1/x.json")
r.json()    # 未 import json 时返回 void（不解析、不报错）
```

`http_adapter.cc:218-227` 经 `CallModuleFunction(api, "json", "parse", ...)` 调用。
方向：json 解析器独立装载（不依赖用户 import），或显式抛错。

## 4. `>:x` 的带引号→str 分支在主协程路径失效（VM I/O）

`InstStdCin`（`lang/c/vm/core/io/stdio.cc:969`）按行首尾引号识别 str，
但主协程路径读入的行保留尾部 `\n`，引号判断永不命中。协程路径正常。
另外，目标未声明时静默按 EOF 成功处理。方向：统一换行剥离，未声明目标时
给出诊断。

## 5. `json.parse` 编码模式的 `ignore` 实为 replace（bytes）

`bytes_methods.cc:108` 接受 `"ignore"` 但实现与 replace 相同（U+FFFD，
不丢字节）。方向：实现真 ignore（跳过无效字节）或拒绝该模式。

## 6. `signal.waitSignal` 未启用信号的错误消息引用不存在的名字

消息文本为 `call signal.EnableSignals first`（PascalCase，实际 API 是
`enableSignals`）。`signal_module.cc` 文案修正即可。

## 7. 重复关键字实参以 `warning:` 前缀报告却按致命错误退出

`Foo(a=1, a=2)` 打印 `warning: duplicate keyword argument 'a'` 并 exit 1，
不运行。方向：消息级别改为 error 前缀（行为不变）。

## 8. 命名嵌套函数不能作调用实参（解析器）

`fns.append(function _(m) { return m })` → "unterminated call" 致命解析
错误。匿名形态正常，return 位置的命名函数正常。方向：解析器放行
命名函数字面量进实参表，或 SPEC 固化该文法限制（SPEC 现已注明限制）。

## 9. `array.linspace(num)` 非整数 / `array.ndarray()` 缺参等错误类不一致（array 模块）

`linspace(start, stop, 2.5)` → `ValueError`（应为 TypeError）。
`array.ndarray()`/`array.eye()` 缺参 → `ValueError`（SPEC 表为 TypeError）。
`array_adapter.cc:353-355, 412-415, 527-529`。方向：按参数类型错误
→ TypeError、值错误 → ValueError 对齐。SPEC 已按现状补注。

## 10. `http` 超时参数非数值静默用默认值

`http.get(url, timeout="abc")` 不报错并使用默认 5 秒（`http_adapter.cc:37-45`），
违反 §12.3.0 严格类型约定（SPEC 已补例外标注）。方向：加类型检查。

## 修复节奏建议

1/4/7/9/10 是小改动，可在常规提交中顺路清理；2/3 需要小的 API 决策；
5/6/8 需语义定论。

## 开发方复核（2026-11-03，item 4 深挖发现）

### item 4 现状：引号分支只是表层，typed 读入存在更深的失效问题

复现扩展（release，管道 stdin，`printf '7\n' | al --code 'x = 0\nx >: int\nprint(x)'`）：

- 非引号 `7\n` 同样不生效，`print(x)` 仍打 0（基线与现行一致，非本次回归）。
- 引号 `"42"` → `ValueError: invalid input for int type: "42"`（单内原表）。
- `abc` → 正确 ValueError（证明行确实读入、解析确实执行）。

即：行读入与解析路径正常工作，但写预声明变量的效果不可见。嫌疑点
（未定位）：InstStdCin 的 slot 解析 × 常量传播/字节码 pass 对
`localDeclNames` 标记变量的折叠 × 主协程路径换行差异的交互。strip 换行
（已实现并验证能让引号分支命中）单独落地无意义，写不进去才是根本问题。
item 4 转为独立深挖项，修复随 typed-read 专项一起做（与 #24 同族的
stdin 路径问题）。

### item 8 勾销

SPEC 已固化该文法限制（本单 8 项原文确认），无实现侧动作。
