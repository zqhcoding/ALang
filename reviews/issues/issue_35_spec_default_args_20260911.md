# Issue #35: SPEC §6.2 默认参数四处失实 + 小节编号断档 + 内置名大小写

- **分类**：SPEC 一致性（函数参数）
- **风险等级**：中
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC4/§E

## 现象（均在基线 `78cdcb41` 实测验证）

### 1. "`function F(a = 1, b)` 非法——解析器会报语法错误"（1834 行区段）
实测 `function F(a = 1, b) { return a + b }` 编译通过且 `F(5, 6) == 11`（exit 0）。`ParseArgument`（`lang/c/parser/parser.cc`）与 `CompileFunction` 参数循环均无顺序检查；仅运行期省略必需参数才报 `missing required argument`。同节 1763 行"必需参数必须排在默认参数之前"只是未强制约定的写法规则，两种表述互相矛盾。

### 2. "负数默认值用 `if param == void` 检查后赋值"（1742 行区段）
调用时省略无默认值参数，在函数体执行**前**即抛 `TypeError: missing required argument`（1835 行区段自己写了），`if param == void` 永远观察不到"省略"。该技巧仅在调用方显式传 `void` 时可行（实测 `K(void)` 可进入检查分支），此前提 SPEC 未写明。

### 3. "不支持 fstr 默认值"（1833 行区段）
实测 `function H(greeting = %"Hello")` 编译通过并返回 "Hello"；`lang/c/compiler/compiler.cc` 显式处理 `LiteralId_fstr` 作为默认值（原样存为字符串）。

### 4. "默认值必须是**正数**字面量（int、float、bool、str）"（1733/1833 行区段）
bool 不是数、str 无正负，"正数"措辞与自己的示例表矛盾（1733 行区段另一处写的是"编译期字面量"，正确）。

### 5. 结构性小问题
- §6.2 小节编号断档：无 6.2.2（6.2.1 → 6.2.3；旧"6.2.2 混合参数"已并入 6.2.1 但未重排，全文件无 6.2.2 交叉引用）。
- §6.3.5（1997 行区段）"不能与内置函数（如 `Print`、`ReadLine`、`range` 等）混用"——实际内置名为小写 `print`、`readLine`（`compiler.cc` `AddGlobalSymbol`），标识符大小写敏感，`Print`/`ReadLine` 是未定义符号。

## 复现

```bash
./output/bin/al -c 'function F(a = 1, b) { return a + b }
<: F(5, 6)'                       # 11（SPEC 称语法错误）
./output/bin/al -c 'function K(x) { if x == void { return "void" } return x }
<: K()'                            # missing required argument（void 技巧观察不到省略）
```

## 修复方案建议（供开发者合入）

1. 1834 行区段改为"顺序不强制；按位置省略必需参数时调用期报 missing required argument"。
2. void 技巧补前提"需调用点显式传 void"，或改为推荐哨兵/可变长方案。
3. 从"不支持"清单删去 fstr；"正数字面量"改回"字面量"。
4. 6.2.3–6.2.5 重排为 6.2.2–6.2.4；`Print`/`ReadLine` 改 `print`/`readLine`。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`
