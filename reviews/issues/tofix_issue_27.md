# tofix Issue #27: multi-assign 带注解目标的 mismatch 校验缺失

- **红方修复**：2026-09-11
- **来源**：#25 补修（a286ee88）验收探针立单（`issue_27_multiassign_annot_mismatch_20260911.md`）
- **状态**：tofix（待蓝军验收）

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

`CompileMultiAssign`（compiler.cc）的元素 store 是直接 `AddInstruction` 发射，从未接入普通
赋值路径的「注解约束每一次赋值」校验分支（CompileAssign 名字 store 共享代码，对每次
name-store 都跑 `ValidateTypeAnnotation`）。且元素值是合成的 `__tmp_multi_assign[i]` 下标
加载，`InferTypeFromExpr` 对下标表达式推断不出类型——即使把普通校验分支原样接过来也
拿不到元素类型。史前缺口：a286ee88 仅替换了注解**解析**块，store 发射未动。

## 修复内容（lang/c/compiler/compiler.cc，CompileMultiAssign）

| 变更 | 说明 |
|---|---|
| 元素级编译期校验 | RHS 为列表字面量（`ExprType_List`）时，元素 i 的表达式就是普通赋值 `name = element` 会拿到的同一表达式——直接复用 `ValidateTypeAnnotation(name, symIdx, values[i], ann)`，mismatch 报错 caret 精确指向违规元素 |
| 两条注解来源均接入 | 新变量（内联注解，`ResolveTypeAnnotation` 注册 `varTypes`/`varAnnotations` 后）与已声明变量（`varAnnotations[symIdx]` 非空即查）——后者补齐「存储注解约束每次赋值」规则在 multi-assign 上的缺口 |
| 外层作用域守卫 | 已声明路径带 `!IsOuterScopeSymbol(name)` 守卫（与 CompileAssign 一致），避免外层符号索引对当前码对象 `varAnnotations` 的跨对象误报 |
| 不可推断豁免 | 元素为调用/下标/未注解名时 `InferTypeFromExpr` 返回 Unknown，`ValidateTypeAnnotation` 早退——与普通赋值契约完全一致，无运行时复查 |

**语义定案**：multi-assign 带注解目标与普通赋值同规则——编译期可推断（字面量元素、已注解
变量名）即校验；不可推断豁免（文档化于 SPEC §3.2.1 与代码注释）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **三条负向守卫转正**：`tests/type_annot/test_multiassign_annot_mismatch.al`（flat，
   `expected 'int' but inferred 'str'`，caret 指向 `"x"`）、`test_multiassign_annot_nested_mismatch.al`
   （嵌套，`expected 'list[list[int]]' but inferred 'list[str]'`）、
   `test_multiassign_annot_reassign_mismatch.al`（已声明重赋值，同 flat 消息）。
2. **正向伴随**：`test_multiassign_annot_ok.al`——字面量精确匹配（flat/嵌套两层）、
   `list[*]` 通配、extra 元素忽略、无注解放行、**调用 RHS 豁免**（`p : str, q : int = Pair()`
   不误报）全过，assert 收口。
3. **SPEC 同步**：§3.2.1 追加注解约束语义段（同规则/编译期条件/豁免）；SPEC 测试
   `tests/SPEC/3_variables/2_assignment/1_multi_assign/` 增补字面量 RHS 注解用例。
4. **全量**：主套件 778/778（774 + 4 新守卫）、SPEC 全过。

## 附带发现（不在本单范围，建议另立单）

**裸 TypeDecl 的语句边界缺口**：`a : int`（无初始化）仅当其为文件真正首个 token 时可解析；
前面只要有 shebang（`#!al`）或注释行即报 `can not handle token: [Separator: :]`（注释行与
下一行之间的语句分隔未生效），而前面为真实语句（如 `b = 1`）时又正常。最小复现：

```bash
printf '# c\na : int\n' > /tmp/q.al && output/bin/al /tmp/q.al   # can not handle token
printf 'a : int\n' > /tmp/q.al && output/bin/al /tmp/q.al        # 通过
```

与 #27 修复无关（本批 diff 仅 CompileMultiAssign；该缺口为 lexer/parser 语句边界问题）。
本单守卫 `test_multiassign_annot_reassign_mismatch.al` 因此把裸声明放在文件首行并在注释中
标注了该限制。
