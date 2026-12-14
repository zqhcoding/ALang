# tofix Issue #27: multi-assign 带注解目标的 mismatch 校验缺失

- 开发方修复：2026-09-11
- 来源：#25 补修（a286ee88）的验收探针立单（`issue_27_multiassign_annot_mismatch_20260911.md`）
- 状态：tofix（待审计方验收）

## 现象（flat 与嵌套均实测 exit 0）

```
a : int, b : str = ["x", "y"]                 # 'int' 目标收到 str 元素，静默放行
x : list[list[int]], b : str = [["s"], "x"]   # 嵌套 mismatch 同样放行
a : int
a, b = ["x", "y"]                             # 已声明变量的重赋值路径也绕过

# 对照（均正确报 compile error）：
a : int = "x"                                 # expected 'int' but inferred 'str'
a : int
a = "x"
```

## 根因

`CompileMultiAssign`（compiler.cc）的元素 store 是直接 `AddInstruction` 发射的，从来没有接入
普通赋值路径的「注解约束每一次赋值」校验分支（CompileAssign 的名字 store 共享这段代码，
每次 name-store 都会跑 `ValidateTypeAnnotation`）。而且元素值是合成的 `__tmp_multi_assign[i]` 下标
加载，`InferTypeFromExpr` 对下标表达式推断不出类型，所以即使把普通校验分支原样接过来也
拿不到元素类型。这个缺口由来已久：a286ee88 只替换了注解的解析块，store 发射没有改动。

## 修复内容（lang/c/compiler/compiler.cc，CompileMultiAssign）

| 变更 | 说明 |
|---|---|
| 元素级编译期校验 | RHS 为列表字面量（`ExprType_List`）时，元素 i 的表达式就是普通赋值 `name = element` 会拿到的同一表达式，因此直接复用 `ValidateTypeAnnotation(name, symIdx, values[i], ann)`。mismatch 报错的 caret 精确指向违规元素 |
| 两条注解来源均接入 | 新变量（内联注解，`ResolveTypeAnnotation` 注册 `varTypes`/`varAnnotations` 之后）与已声明变量（`varAnnotations[symIdx]` 非空即查）都接入。后者补齐「存储注解约束每次赋值」这条规则在 multi-assign 上的缺口 |
| 外层作用域守卫 | 已声明路径带 `!IsOuterScopeSymbol(name)` 守卫（与 CompileAssign 一致），避免用外层符号索引去查当前码对象的 `varAnnotations` 造成误报 |
| 不可推断豁免 | 元素为调用、下标或未注解名时，`InferTypeFromExpr` 返回 Unknown，`ValidateTypeAnnotation` 提前返回。这与普通赋值的契约完全一致，没有运行时复查 |

语义结论：multi-assign 的带注解目标与普通赋值适用同一条规则。编译期可推断（字面量元素、
已注解变量名）就校验，不可推断则豁免，该规则写入 SPEC §3.2.1 和代码注释。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 三条负向守卫转为通过：`tests/type_annot/test_multiassign_annot_mismatch.al`（flat，
   `expected 'int' but inferred 'str'`，caret 指向 `"x"`）、`test_multiassign_annot_nested_mismatch.al`
   （嵌套，`expected 'list[list[int]]' but inferred 'list[str]'`）、
   `test_multiassign_annot_reassign_mismatch.al`（已声明变量重赋值，报错消息与 flat 相同）。
2. 正向伴随用例：`test_multiassign_annot_ok.al`。字面量精确匹配（flat 和嵌套两层）、
   `list[*]` 通配、多余元素忽略、无注解放行、调用作为 RHS 时豁免（`p : str, q : int = Pair()`
   不误报）全部通过，以 assert 断言收尾。
3. SPEC 同步：§3.2.1 追加注解约束语义段（同规则、编译期条件、豁免）；SPEC 测试
   `tests/SPEC/3_variables/2_assignment/1_multi_assign/` 增补字面量 RHS 的注解用例。
4. 全量：主套件 778/778（774 加 4 个新守卫），SPEC 全过。

## 附带发现（本单内一并修复，2026-09-11）

裸 TypeDecl 的语句边界缺口：`a : int`（无初始化）只有当它是文件真正的第一个 token 时才能解析；
前面只要有 shebang（`#!al`）或注释行就报 `can not handle token: [Separator: :]`。最小复现：

```bash
printf '# c\na : int\n' > /tmp/q.al && output/bin/al /tmp/q.al   # 修复前 can not handle token
printf 'a : int\n' > /tmp/q.al && output/bin/al /tmp/q.al        # 通过
```

根因：注释只在表达式解析内部被跳过（`ParseExpr` 入口与各二元运算循环），语句分发层
（`ParserCode`）不跳过。分发顺序中排在 `ParseAssign` 之前的 handler（extern、return、裸 TypeDecl）
在 Comment token 上直接失败；随后 `ParseAssign` 的表达式尝试会消耗掉注释，失败时又不回退
位置。关键字语句（if/while/function/class）因此"碰巧"能工作：轮到它们时注释已经被消耗掉了。
裸 TypeDecl 的情况是 `a` 已被 `ParseStmtExpr` 成功解析成表达式语句，剩下的 `:` 没有 handler 认领。

修复（lang/c/parser/parser.cc `ParserCode`）：语句入口统一调用 `SkipCommentTokens()`（包括
inline/static/const 修饰符循环内部），所有语句都在真实 token 上开始分发。这次修复同时让以下
形态通过：

- `# c\na : int`（裸声明，q2）
- `#!al\na : int, b : str = ["x", "y"]`（p1：shebang 之后直接触发 #27 的 multi-assign 校验）
- `# c\nreturn ...`（函数体内，此前同样依赖"解析失败时顺带消耗注释"的巧合）
- `# c\nextern ...`
- 注释与 if/while/function/class 的组合（回归确认）

守卫：`tests/SPEC/1_comments/1_single_line/1_hash/test_comment_hash.al` 扩展了一组"注释与
任意语句种类"的用例（裸声明、return、if、while、function、class，全部用 assert）；
`test_multiassign_annot_reassign_mismatch.al` 恢复常规注释前置布局，它本身就是回归守卫。

排查记录（不是 bug，留档）：嵌套函数内 multi-assign 对外层名的赋值会创建局部影子
（`x, y = [5, 6]` 与普通 `x = 5` 行为一致）。SPEC §6.5 已明确 Python 式作用域结论：
赋值默认局部，修改外层名需要 `extern`，因此这不是缺口。
