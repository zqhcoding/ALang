# tofix_issue_297 — 裸注解图参数编译 SIGSEGV

- 状态: resolved（2026-11-19 修复已合入仓库并验收）
- 登记日期: 2026-11-19
- 关联: `issue_297_graph_param_annotation_compile_segv_20261119.md`；
  守卫 `tests/graph/test_graph_params.al`
- 范围说明: 本单为编译期崩溃修复（裸注解图参数分支补齐）。图参数注解的
  运行时 MRO（方法解析顺序）校验与函数参数一致，随 `RecordParamAnnotation` 复用生效，
  没有其余遗留问题。

## 定案

parser 裸注解参数形态（`Assign{value=nullptr, typeName=非空}`）进入
`CompileGraph` 参数循环后，带默认值分支直接解引用 `Assign.value->type`
（fault addr 0x0，指令序列 `ldr x8,[x8,#0x10]; ldr w8,[x8]; cmp w8,#0xd`）。
`CompileFunction` 与类方法参数循环已同步裸注解分支，图参数循环为唯一遗漏点。

## 修复内容

- `CompileGraph` 参数循环新增裸注解分支：记录 argName + 空默认 Constant +
  `RecordParamAnnotation`；
- 带默认值（Literal）分支同步调用 `RecordParamAnnotation`（此前图参数注解
  一律被静默丢弃）；
- 无效形态维持原有 `RaiseFrontendFatal` 引导报错。

## 验收

- `bash tests/run.sh --test tests/graph/test_graph_params.al`：三轮全部通过
  （修复前稳定 SIGSEGV）；
- `bash tests/run.sh --only graph,type_annot`：三轮全部通过；
- clang-format 门通过（clang-format 23.1.1）。
