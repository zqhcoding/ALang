# tofix_issue_455 — 循环闭包捕获语义：每次迭代新建绑定 + 块作用域

- **状态**: tofix（2026-12-10 开发方实现；2026-12-12 按审计意见修订，待审计方验收）
- **对应发现单**: `reviews/issues/issue_455_loop_closure_capture_semantics_20261210.md`

## 设计决定

需求单要求在“共享槽位”和“每次迭代新建绑定”之间做出选择并写入 SPEC。选择的是**每次迭代新建绑定**，
它作为块作用域规则（见 `reviews/mainstream_deviation_audit_20261210.md` 第 3 节）的一部分实现：

1. **for-in 元素每次迭代新建绑定**。每次迭代的绑定相互独立；循环体内创建的闭包捕获当次迭代的绑定，
   同一次迭代里的后续写入对这些闭包可见。下一次迭代开始时，上一次迭代的绑定经
   `Inst_CloseSlotUpvalue` 冻结。循环结束后，元素名随循环块一起失效。
2. **元素名遮蔽同名的已有绑定**。元素不写入外层槽位；用 `extern` 声明的元素名仍然对应外层绑定
   （§6.7 不变）；同名的 `const` 绑定被遮蔽，不被写入。
3. **while 的计数变量是普通局部变量**，保持原有的共享槽位行为。
4. **循环结束后读取元素名是编译错误**。模块级的循环相同，元素绑定不写入模块命名空间。

## 变更面

- 编译器：`stmt_control.cc` 中元素的绑定改为 `AddSymbolNoMap`，迭代器表达式编译之后再
  `BindSymbolName`，因此迭代器表达式看到的是循环前的绑定。循环体末尾发射 `Inst_CloseSlotUpvalue`，
  只在循环体内的闭包捕获了该槽位时发射（`CapturedSlotsSince` 扫描新编译代码的 freeVarNames）；
  没有捕获的循环不增加指令，JIT 行为不变。循环体中新建的绑定在每次迭代开始时由 `Inst_ResetSlot`
  复位，循环结束后随块失效。
- 指令：`instruction.list` 增加 `Inst_CloseSlotUpvalue`、`Inst_ClearSlot`、`Inst_ResetSlot`。
  VM 侧的处理在 `control.cc`，另有无捕获槽位的关闭函数 `VM::CloseUpvalueForSlot`（`vm.cc`）。
  三条指令的栈效应都是 0。JIT 录制器把 `ClearSlot` 记为 IR_NOP，不录制 `CloseSlotUpvalue` 和
  `ResetSlot`，含捕获的循环在解释器中执行。
- 块作用域：`compiler.h` 的 `BlockOwnedScope` 按所属代码登记块内新建的绑定，嵌套函数的槽位不会登记到
  外层的块里。`PopBlockScopeWithClear` 在块结束时结束这些绑定，循环体的清理推迟到循环出口
  （`FlushLoopClears`）。编译期用 `expiredNamesByCode_` 记录已经失效的名字（`NameExpired`）：
  读取失效的名字是编译错误，对它重新赋值会新建绑定。模块级块内新建的绑定记录在 `blockScopedSyms`，
  不同步到模块命名空间。
- 缓存：`.alc` 缓存的失效由 build-id 的源码指纹覆盖。

## 验证记录（macOS arm64，2026-12-12）

- `tests/functions/test_loop_capture.al`：for-in 迭代闭包 `[0,1,2,3,4]`、嵌套循环 `[0,1,2,10,11,12]`、
  while 计数变量 `[3,3,3]`、同一次迭代内的写入对闭包可见 `[6,7,8]`。
- 块作用域的回归用例在 `tests/control_flow/` 下：`test_block_scope_nested_function_loop_clear.al`、
  `test_for_in_module_level_element.al`、`test_loop_body_read_before_assign.al`、
  `test_try_block_scope.al`；另有 `tests/functions/test_closure_capture_shadowed_binding.al`。
- 迁移：已有的测试按新规则改写（条件初始化改为先声明名字，删除或翻转“循环结束后仍然可读”的断言），
  标准库 `logging.al` 同样改为先声明名字。
