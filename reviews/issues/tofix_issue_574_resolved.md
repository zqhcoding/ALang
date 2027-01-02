# tofix_issue_574 — eval 合并时重映射方法表与父类索引，并把已定义的类交给 eval 编译器（#574）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_574_eval_class_method_dispatch_20261227.md`

## 根因

首轮修复（`lang/c/vm/core/eval.cc`）：eval 合并只重映射指令，`methodTable` 与 `parentClassCodeIndex` 两个代码索引字段漏配；
已在并入 VM 代码表后、`InternCodeSymbols` 之前补上。

审计方验收时的残留：父类与子类由两次 eval 定义时，继承方法抛 `AttributeError`。eval 每次新建编译器，第二个字符串的编译器不知道
前一次 eval 定义的类：编译子类时既找不到同模块的类信息，也找不到跨模块的类信息，继承属性的符号与 `InheritAttrInit` 标记没有
发出，实例的属性布局里没有父类的属性。运行时按名字解析父类与初始化段的能力本来就在，缺的只是编译期的信息。从宿主模块的类
继承（主模块定义父类、eval 定义子类）是同一形态，此前同样不工作。

## 修复内容

- `lang/c/compiler/compiler.h` 与 `module_import.cc` 新增 `Compiler::RegisterResidentClasses(std::vector<Code>)`，把一组类代码
  登记到一个合成模块下，类可以沿跨模块基类路径继承它们。
- `lang/c/vm/core/eval.cc` 在编译之前把 VM 代码表里现有的全部类代码（宿主模块与更早的 eval 字符串定义的类）交给 eval 编译器。

## 守卫

`tests/builtin/test_eval_class_method_two_eval_inherit.al`（审计方新增）；`tests/builtin/test_eval_class_method.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

两个守卫通过；从宿主模块的类继承、eval 定义空子类继承属性与方法两种形态另行探针通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/builtin/test_eval_class_method_two_eval_inherit.al` 在基线构建 `8bbf8df53` 判负，当前构建通过；
`test_eval_class_method.al` 通过，两个守卫在三平台套件运行的每一轮通过，Linux x86_64 ASan 构建上四种环境都没有 sanitizer 报告。
修复经代码审读确认：eval 合并时重映射方法表与父类索引，已定义的类交给 eval 编译器。遗留观察见审计报告：eval 中与常驻类同名的
类如何归属没有文档约定。
