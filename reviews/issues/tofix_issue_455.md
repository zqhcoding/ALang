# tofix_issue_455 — 循环闭包捕获语义定案：逐轮新绑定 + 块作用域落地

- **状态**: tofix（2026-12-10，开发方实现落树，待审计方验收）
- **对应发现单**: `reviews/issues/issue_455_loop_closure_capture_semantics_20261210.md`

## 设计定案

需求单要求 ALang 侧在"共享槽位（现行为）"与"逐轮新绑定（对齐 JavaScript `let` for-of /
Swift / Kotlin / Go 1.22）"之间定夺并写入 SPEC。定案取**逐轮新绑定**，并作为块作用域
（Model B，见 `reviews/mainstream_deviation_audit_20261210.md` 第 3 节）的一部分落地：

1. **for-in 元素永远创建逐轮新绑定**：每轮迭代是独立绑定；循环体内创建的闭包捕获当轮
   绑定（同轮后续写入对同轮闭包可见，JS `let` 完整保真）；下一轮开始时上一轮绑定经
   `Inst_CloseSlotUpvalue` 冻结（复用既有 `Upvalue::CloseNow` 生命周期，零新值类型）；
   循环结束后元素名随循环块死亡。
2. **元素名遮蔽同名既有绑定**：元素永不写入外层槽位；`extern` 元名仍走外层绑定
   （§6.7 不变）；`const` 同名绑定被遮蔽而非写入。
3. **while 计数变量维持共享槽位**（普通局部，票面选项 2 的明确边界）。
4. **模块级循环**的元素是模块全局：闭包读取实时全局视图（最后一次迭代的值），SPEC
   文档化该差异。

票面复现三形态全部转绿：for-in 直接 `[1,2,3]`、helper 形态 `[1,2,3]`、while 直接
`[3,3,3]`（共享语义按定案保留并钉死）。

## 变更面

- 编译器：`stmt_control.cc` 元素绑定改为 `AddSymbolNoMap` + 迭代器编译后
  `BindSymbolName`（迭代器表达式看到循环前绑定）；循环尾条件发射
  `Inst_CloseSlotUpvalue`（仅当体闭包实际捕获该槽位——`CapturedNamesSince` 扫描新编
  译代码的 freeVarNames；无捕获循环零额外指令，JIT 行为不变）；循环退出点
  `KillName` + `Inst_ClearSlot`（未捕获槽位）；`~arr`/`range` 特化同待遇。
- 指令：`instruction.list` 新增 `Inst_CloseSlotUpvalue`/`Inst_ClearSlot`；VM 处理函数
  （`control.cc`）+ `VM::CloseUpvalueForSlot`（`vm.cc`，复用 `Upvalue::CloseNow`）；
  融合回溯 `StackEffectOf` 登记（均为 0 栈效应）；JIT 录制器 ClearSlot 记 IR_NOP、
  CloseSlotUpvalue 不入白名单（含捕获循环退回解释器）。
- 块作用域（Model B）：`compiler.h` `BlockOwnedScope`（按所属代码登记，嵌套函数绝不
  注册进外层块作用域）+ `PopBlockScopeWithClear`（循环体延迟清槽到循环出口，
  `FlushLoopClears`）+ `killedNamesByCode_`（死名编译期门控，读=引导错误、写=新绑
  定）；`FindGlobalSymbolIndex` 改读权威名字映射（池扫描在重名下命中旧条目）。
- 缓存：`kCompilerSemanticsVersion` 5→6（新指令 + 发射变化）；eval/exec 帧保留名字
  映射条目（dict 解析依赖）。

## 验证记录（macOS arm64，2026-12-10）

- `tests/functions/test_loop_capture.al` 重写为逐轮绑定钉测：for-in 三轮闭包
  `[0,1,2,3,4]`、嵌套循环 `[0,1,2,10,11,12]`、while 共享 `[3,3,3]`、同轮突变可见
  `[6,7,8]`。
- 迁移清扫：约 20 个类别的存量钉测按新契约翻转（条件初始化改预声明模式、循环后
  存活断言删除/翻转、元素遮蔽语义钉测、stdlib `logging.al` 预声明迁移、GC 计数测试
  预声明迁移）。
- 聚焦回归：`--only control_flow,functions,operators,class,jit,gc` 365/365×3 轮 +
  GC 三轮 77/77；`--only coroutine` 185/185×4 轮（`ClearSlot` 越界在并行 worker 下
  修复为与 `InstStoreLocal` 一致的惰性扩容后全绿）。
