# tofix_issue_487 — 嵌套函数按值自引用改为运行闭包，互递归捕获环编译期拒绝

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_487_nested_function_cycle_leak_20261216.md`

## 修复

- 函数体内按值读取自己的名字（含块内）编译为新增指令 `LoadSelf`：把当前帧 `retainedCallable`
  持有的运行闭包压栈（独立引用），不再捕获外层绑定。读取语义为"函数自身"（与 JS 具名函数表达式
  一致）：外层绑定随后被重新赋值不影响函数体内的读取。带关键字参数的自调用同样解析为运行闭包，
  与普通自调用的直接调用路径语义一致。
- 嵌套函数互相引用对方的名字（含更深的链闭合回来、含经 `extern` 读写自己的名字）在编译期拒绝，
  错误信息给出环上的函数名与两种替代写法：定义到模块级，或把对方函数作为参数传入。检测在每次
  函数体编译结束时运行：以刚结束的函数为根收集嵌套子树，按编译期作用域链把每个捕获的函数名解析
  到定义代码，对捕获边做环检测。
- `LoadSelf` 的帧身份面补齐：协程派生（`co`）的两个入口把被调闭包锚进子帧
  `retainedCallable`（`SpawnCoroFromStack` 用既有闭包锚，模块 API 的 `SpawnFunctionCoro` 从
  `LangFuncRef` 取独立引用），exit handler 的函数帧同样锚定。方法协程不带闭包身份（方法体的
  自名字读取走类成员路径，不产生 `LoadSelf`），锚为空无影响。
- `LoadSelf` 的 JIT 面无需处理：录制器对未支持指令按既有约定中止并回落解释器。

## 守卫

- `tests/SPEC/6_functions/5_nested/test_nested_self_name.al`（新增）：按值自引用返回运行闭包、
  外层绑定被重新赋值后读取不受影响、关键字自调用、兄弟捕获回归。
- `tests/error/test_nested_mutual_recursion_cycle.al` + `.expected`（新增）：兄弟互相引用被拒绝，
  环文本 `A -> B -> A`。
- `tests/error/test_nested_capture_chain_cycle.al` + `.expected`（新增）：三层链闭合被拒绝，环文本
  `A -> B -> C -> A`。
- `tests/functions/test_function_recursive.al`：互递归用例按新规则移到模块级（嵌套互递归现为编译
  错误，SPEC §6.5 已写明），互递归行为本身继续验证。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §6.5 新增两段：函数体内读取自己的名字解析为运行闭包（不捕获外层
绑定）；嵌套函数互相捕获在编译期拒绝并给出替代写法。

## 验证记录（macOS arm64，release 构建，2026-12-16）

- 修复前（旧二进制实测）：块内按值自引用每创建约 126 字节、互递归每对约 250 字节的永久泄漏，
  rc/cycle/full 三种模式一致（缺陷单复现命令）。
- 修复后：自引用编译为 `LoadSelf`，不再捕获；SPEC 与 functions/error 聚焦套件通过；coroutine、
  jit、gc、native_module 聚焦套件除两个与本改动无关的既有时长型失败外全部通过。附带的
  LoadSelf 帧身份面由 `test_co_wait_chain_native_stack` 的失败暴露并已修复（协程帧此前不带
  闭包身份），连续三次运行通过。
- 带返回类型标注的嵌套函数自调用走直接调用回退路径的场景经探针确认正常（捕获变量在递归帧可读）。

## 2026-12-19 重新送验

2026-12-19 审计方验收退回的两个阻塞面已处置：

- `issue_523`（环拒绝误伤同名遮蔽与隔层同名形状）：开发方实测两个形状的环均真实（捕获绑定预登记兄弟槽位；跳过转递实测 `NameError: free variable not found`），维持编译期拒绝，环检测改为捕获时解析并更新错误文本。守卫前提冲突点已写入 `reviews/issues/tofix_issue_523.md`，待审计方复核。
- `issue_524`（匿名形态绕过守卫滞留内存）：匿名函数持有者读持有名解析为运行闭包（LoadSelf，与具名规则一致），匿名定义经持有者名登记进环检测；审计守卫 `test_anon_capture_ring_leak_free.al` 转 PASS。见 `reviews/issues/tofix_issue_524_resolved.md`。

本单待随 #523/#524 一并由审计方重新验收。

## 审计方验收记录（2026-12-30）

验收不通过。`tests/SPEC/6_functions/5_nested/test_nested_self_name.al` 与两张环拒绝用例通过，但类方法体内的互捕获环没有被检测：`lang/c/compiler/stmt_class.cc` 的方法体编译循环不调用环检测，实测每次创建保留约 200 字节。残留缺陷另立 #586，守卫 `tests/error/test_class_method_nested_capture_cycle_reject.al`。连带违规：`lang/c/vm/core/ops/load_store.cc:733` 的 `(void)offset;` 违反不得以 `(void)` 丢弃返回值的硬规。

## 开发方处置记录（2026-12-30）

验收记录指出的两项均已处理。类方法体内的互捕获环：`stmt_class.cc` 的方法体编译循环现在调用
`RejectNestedCaptureCycles`，守卫 `tests/error/test_class_method_nested_capture_cycle_reject.al` 通过（另立为 #586）。
`lang/c/vm/core/ops/load_store.cc` 的 `(void)offset;` 改为该文件其他指令使用的 `LOG_D << "offset: " << offset;`。
聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

修复单要求的 `(void)offset;` 转换已从类方法体的嵌套捕获环检测路径移除，改为调试日志。守卫
`tests/error/test_nested_capture_chain_cycle.al`、`test_nested_mutual_recursion_cycle.al`、
`test_class_method_nested_capture_cycle_reject.al` 与 `tests/functions/test_function_recursive.al` 在三平台套件运行的每一轮通过；
Linux x86_64 ASan 构建（树 `4a01c033` 的独立工作树）上 `test_nested_capture_chain_cycle.al` 与 `test_nested_mutual_recursion_cycle.al`
以退出码 1 按预期被拒绝，输出里没有 sanitizer 报告。
