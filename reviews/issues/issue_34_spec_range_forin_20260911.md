# Issue #34: SPEC §5.2.2 迭代章：range 非惰性、for-in 异常类错标、continue 残句、模块遮蔽恢复过宽

- **分类**：SPEC 一致性（控制流/迭代）
- **风险等级**：中
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项处理完成；实现已修复或 SPEC 已刷新，记录见
  reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC3/§E

## 现象（均在基线 `78cdcb41` 验证）

### 1. range() 被列为"惰性迭代器"
§5.2.2（1381–1383 行区段）："部分函数返回**惰性迭代器**……`range(...)`（数值序列）…"。实现方面：
range intrinsic 完整物化成 list（`lang/c/vm/vm.cc` 的 range 分支逐元素 push_back，
`className = "list"`）。编译器 T9 特化也只是把单参 `for x : range(N)` 降为计数循环。
这与 §5.2.3"生成整数列表"、§18.6 `-> list` 直接矛盾。§5.2.2 的惰性管道示例能工作，
是因为 `filter` 返回迭代器，与 range 无关。

### 2. for-in 类型错误异常类错标
§5.2.2（1369–1370 行区段）："否则抛 `RuntimeError`（`for-in requires a list, string, bytes, or iterator`）"。实现抛 `TypeError`（`lang/c/vm/vm.cc:12374`），错误消息文本一致。TypeError 与 RuntimeError 是并列类（均直接继承 Exception），文档写错类名会误导 `catch e : 类型` 过滤。

### 3. "迭代器被放弃"括号残句自相矛盾
1388–1389 行写"迭代器被提前放弃（`break`、`continue` 后循环退出、迭代器被垃圾回收）时剩余元素永不计算"，而 1391–1392 行写"`continue` 前进到下一个元素"。`continue` 不会导致循环退出或放弃迭代器，1388 行的括号列举属于排版遗留的残句。

### 4. 模块命名空间恢复声明过宽
1309–1312 行（§5.2.2）：元素名与 import 模块同名时"循环结束后重新解析回模块命名空间"。该恢复仅对模块级 import 成立（`tests/control_flow/test_for_elem_module_shadow.al` 同文件 159–163 行明确记录例外：函数作用域 `import path` 后 `for path : ...` 在函数剩余部分持续遮蔽）。SPEC 无保留地陈述"循环结束后恢复"。

## 复现

```bash
./output/bin/al -c 'try { for x : 5 { } } catch e { <: type(e).name }'   # TypeError（SPEC 称 RuntimeError）
```

## 修复方案建议（供开发者合入）

1. §5.2.2 惰性迭代器清单删除 `range(...)`（保留 map/filter/re.findIter 等），或注明 range 当前物化。
2. `RuntimeError` 改 `TypeError`。
3. 括号列举中删去 `continue`（放弃迭代器的只有 break、异常、提前返回）。
4. 模块遮蔽条款加限定"仅限模块级 import；函数作用域内 import 为已知例外"（或修复编译器后保留原文）。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；异常类名族另见 #38/#48/#49
