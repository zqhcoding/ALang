# Issue #36: SPEC §7 类章矛盾：type(e).name 大小写、原生类命名参数、私有接收者限制、优先级注释

- **分类**：SPEC 一致性（类与对象）
- **风险等级**：中（`type(e).name` 两说直接导致 §27.7 示例断言失败）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项处理完成；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC12

## 现象（均在基线 `78cdcb41` 验证）

### 1. `type(e).name` 返回值四处两说
- §7.11（3106 行区段）`<: type(e).name # "exception"`（小写）
- §18.1.4 与 §27.1（14447 行区段）均为 `"Exception"`（大写）
- 实现：`type()` 返回异常的 `className`（`lang/c/vm/vm.cc:8143` 仅 className 为空才回退小写 "exception"）；构造 `Exception("x")` → `"Exception"`，捕获 `ZeroDivisionError` → `"ZeroDivisionError"`。小写回退实际不可达。
- 连锁：§27.7 示例 `assert(type(e).name == "exception")` 按原文运行**必失败**；§18.1.4 12031 行区段"无论是构造还是捕获的 RuntimeError 都返回 `"exception"`"同样失实，且其除零示例注释 `# "RuntimeError"` 实为 `"ZeroDivisionError"`（§27.5.7 层次亦如此）。

### 2. "原生类构造函数不支持命名参数"（§7.11，3115 行区段）
实测 `e = Exception(message="kw")` 成功且 `e.message == "kw"`。实现支持命名参数。

### 3. 私有成员"只能在类方法内部访问"措辞不精确（§7.10，3045/3083 行区段）
实现仅放行 `this`/`self`（或隐式裸名）接收者：`lang/c/compiler/compiler.cc:7364`（`IsPrivateAccess`，`entityName != "this" && != "self"` 即拦截）。实测同类另一实例在方法内访问 `other._balance` 同样报编译错误。SPEC 自然读法（同类方法内可访问任意同类实例）与实现不符。

### 4. §7.5.7 优先级注释与表格矛盾 + "lambda"
- 2754 行区段内联注释"优先级 2：类实例化 > 方法 > 局部函数"与本节优先级表（3=局部函数/闭包、4=方法表，2721–2722 行区段）及实测（局部优先于方法）矛盾，应为"类实例化 > 局部函数 > 方法"。
- 2721 行区段优先级 3 提及"或 lambda"——语言无 lambda（parser/keyword.list 均无，§18.9 未实现清单也未列），全 SPEC 仅此一处。

## 复现

```bash
./output/bin/al -c 'try { Exception("x") } catch e { <: type(e).name }'   # Exception（非 exception）
./output/bin/al -c 'e = Exception(message="kw")
<: e.message'                                                              # kw（SPEC 称不支持）
```

## 修复方案建议（供开发者合入）

1. §7.11/§18.1.4/§27.7 统一为类名口径："返回具体异常类名（`Exception` 根类实例为 `"Exception"`；运行期错误为其具体类名如 `"ZeroDivisionError"`）"。
2. 删除"不支持命名参数"限制描述；§7.10 补"仅限 this/self/裸名接收者"；2754 行注释改序；删"或 lambda"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；§27 侧细则归 #49；原生类继承崩溃归 #28
