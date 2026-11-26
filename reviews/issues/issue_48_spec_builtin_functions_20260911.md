# Issue #48: SPEC §18 内置函数/异常格式矛盾族：assert、input()、print sep/end、dict 奇参、eval、any/all 缺失等

- **分类**：SPEC 一致性（§18 其他特性）
- **风险等级**：中（多处在文档内自相矛盾或与实现相反）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC11

## 现象（均在基线 `78cdcb41` 验证）

### 表内自相矛盾
1. **assert**：12463 行区段"**强求 SlotBool**（真布尔值）；非 bool 的 truthy 值会失败" vs 同节 12479 行区段"`assert` 接受任意值（不要求 SlotBool）"、12485 行区段"`assert(x > 0) # truthy 检查`"、§27.5.4"cond 为 falsy 时抛出"。实现接受任意 truthy（`lang/c/vm/vm.cc:7866` 注释自证；实测 `assert(1)`、`assert("x")` 通过）。
2. **input()**：12262/12439 行区段"读取一行输入返 str（**不自动推断类型**，Python 风格）/用户自行用 int() 转换" vs §4.8.1/§4.8.2"自动推断类型"与实现（`vm.cc:8529`：引号→str、数字→int/float、否则 str；EOF 返 void）及 `tests/io/test_feedInput.al` 断言，可见 §18.6 侧描述错误。

### 与实现不符
3. **print/println**：12260–12261/12426–12427 行区段签名含 `sep`/`end` 关键字参数；实现为固定空格分隔、无任何 kw 处理，实测 `print("a","b", sep="-")` → `intrinsic function 'print' does not support keyword arguments`（`vm.cc:14043` 区段）。print 不换行 / println 换行。
4. **dict 奇数参数**：三处（12230/12324/12328 行区段）称抛 `ValueError`；实现抛 **`TypeError`**（`vm.cc:7817`），且与同节"类型/参数错误时抛 TypeError"自相矛盾。
5. **open()**：总述（12212 行区段）"内置函数无需 import 即可全局使用"，但 `open()` 需先 `import fs`（`vm.cc:9744` `RuntimeError: open() requires the fs module to be imported`；实测无 import 时报该错）。
6. **eval/exec 编译错误**：12475 行区段异常表称抛可捕获 `RuntimeError`；实测 `try { eval("x : =") } catch e {…}` 未被捕获，直接打印编译诊断 exit 1（编译器 ReportError 致命路径）；eval 内**运行期**错误才可捕获（实测捕到 ZeroDivisionError）。
7. **e.className**：11992 行区段标注"异常类名（**int**）"，实现返回字符串（空名回退 "exception"）。

### 文档缺失/失实引用
8. **any()/all()**：已注册实现（`lang/c/compiler/compiler.cc:7707`；实测 `any([1==2, 2==2])` → true，且仅接受恰好 1 个 list 参数），函数总览与全 SPEC 均未记载。
9. §18.1.4 引用"详见 §18.3 `type()` 返回值表"，但 §18.3 只有 7 个示例，无任何返回值表。
10. **yield**：§18.9（12657–12662 行区段）把 `yield` 列为"保留关键字，解析时产生错误"，实际上 `yield` 语句已实现（§13.9 整节、`keyword.list` 现役、`CompileYield`），实测 `function Generate() { yield value }` 正常编译；仅带值生产器 yield 未实现。
11. **过程性措辞**：12179/12205 行区段出现"参数化校验范围（**阶段 4 定案**）/校验规则细则（**阶段 4 定案**）"。用户文档不应引用过程代号（对应校验规则已由上游 `53ed2afb`/`711a0423` 等实现，措辞应改为陈述现状）。
12. **assert() 零参（2026-09-12 复核补充）**：签名表外的零参调用 `assert()` 静默 no-op：不抛 `TypeError`、不断言失败、返回 void（实测 rc=0 无输出）；与 §18.6 总述"类型/参数错误时抛 `TypeError`"不符，宜补 arity 校验或另立工单。

### §18.1.4 异常输出格式（与 #36 交叉）
13. `<: e` 是否带类名前缀：11995 行区段"`<: e # <filename:lineno:colno>: <message>`" vs 12115 行区段（§18.1.6）"具体类异常实例…`<file>:<line>:<col>: <类名>: <message>`"。实现含类名（`vm.h` `ExceptionStrIncludesClassName`，注释引用 §18.1.6）。
14. 12116 行区段"`Exception` 根类实例 / 用户 throw 的字符串、整数等 → `<file>:<line>:<col>: <原值>`"：实测用户 `throw "hello"` 后 `<: e` 输出裸值 `hello`（无前缀）；`Exception("boom")` 才有前缀无类名。应拆成两行。

## 复现

```bash
./output/bin/al -c 'assert(1); <: "ok"'                            # ok（SPEC 称强求 SlotBool 会失败）
./output/bin/al -c 'print("a","b", sep="-")'                        # does not support keyword arguments
./output/bin/al -c 'try { eval("x : =") } catch e { <: "caught" }'  # 未捕获，致命 exit 1
```

## 修复方案建议（供开发者合入）

1. assert 统一为"falsy（truthiness）即抛 AssertionError，默认消息 `assertion failed, got <value>`"；input() 行改"自动推断类型（引号→str、数字→int/float、否则 str；EOF 返 void）"。
2. print/println 签名改 `(...any) -> void`（或决定实现 sep/end 另立功能单）；dict 奇参三处改 TypeError；open 行补"需先 import fs"；eval 行改"字符串编译失败为致命诊断（不可捕获）；运行期错误按正常异常抛出"。
3. 函数总览补 `any(list)`/`all(list)`（含单 list 参数约束）；e.className 改 (str)；§18.3 补 type() 返回值总表或改引用；yield 行改"`yield` 语句已实现（见 §13.9），带值生产器 yield 未实现"；删"阶段 4 定案"措辞。
4. §18.1.4 `<: e` 注释补 `<类名>:` 段；§18.1.6 拆分"Exception 根类实例（有前缀）vs 用户 throw 原始值（裸值）"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；type(e).name 大小写归 #36；异常目录归 #49；注解校验已由上游修复（见审计报告"上游已解决"表）
