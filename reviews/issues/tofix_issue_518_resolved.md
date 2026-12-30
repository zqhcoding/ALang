# tofix_issue_518 — JIT 编译后的 this 接收者属性存储污染接收者槽位（整型假 TypeError、浮点 SIGSEGV）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_518_jit_receiver_attr_store_smash_20261219.md`

## 根因

三处缺陷叠加，全部在 ARM64 后端的 store-attr 编译路径，解释器路径无缺陷：

1. **浮点 store 帮助函数实参寄存器错位**：`CompileStoreAttr` 浮点分支按旧签名
   （status 在 X2）发实参，把类别索引写进 X3、状态指针写进 X4；而
   `JitStoreAttrFloat(objPtr X0, flatIdx X1, value D0, recordedClassCodeIndex X2,
   status X3)` 的浮点值占 D0，尾部整型参数比整型分支低一槽。结果是帮助函数把
   `*status = 0` 写到「记录类别索引值」这个地址（类别索引为 1 时即写地址 0x1，
   实测 SIGSEGV fault addr 0x1），类别守卫读到的是栈上垃圾。
2. **状态检查按 64 位读 32 位字段**：store 后的状态检查用 `LDR X17`（64 位）读
   4 字节状态槽，状态槽上方的陈旧栈字节并进比较，成功的 store 也被判定为失败，
   无条件触发 redo 重放。其余全部帮助函数状态检查都用的是 32 位 `LDR W`，
   唯独此处不一致。
3. **redo 重放臂丢失对象标签**：redo 存根从 IR 寄存器（存根发出时从栈帧泄漏槽
   读回）取接收者裸值交给 `FromRawAdoptRef`；而对象装载点在装载时就剥掉
   NaN-box 标签，寄存器里是无标签裸指针。`FromRawAdoptRef` 按标签解码，无标签
   裸指针落进 float 标签域，解释器重放 store 时接收者变成 float 型槽，报
   `expected object slot for StoreAttr, got: float`（整型值形状的假 TypeError
   即来自此）。

## 修复

1. `lang/c/jit/trace_compiler_arm64.cc` 浮点分支：类别索引改发 X2、状态指针改发
   X3，与 `JitStoreAttrFloat` 现行签名对齐（整型分支本就正确，未动）。
2. `lang/c/jit/trace_compiler_arm64.cc` store 状态检查改 32 位 `LDR W`，与其余
   帮助函数状态检查一致。
3. 两个后端的 `EmitAttrRedoStubs`：pushObj 形态的接收者裸值统一按
   `裸值 & kPtrMask | kTagObject` 重建对象标签后再交给重放（已带标签的输入
   与此等价，剥过标签的裸指针重建标签；接收者为 null 时保持 null，由解释器
   重放时自行报错）。

## 守卫

`tests/jit/test_jit_receiver_attr_store.al`（审计方守卫，未改动）：整型值形状、
浮点值形状、`n=1023` 触发边界断言，修复后直跑 PASS。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前实测：整型值形状 JIT 下假 TypeError rc=1（redo 重放时接收者为 float 型
  槽）；浮点值形状 SIGSEGV rc=139，lldb 断点定位 `JitStoreAttrFloat+60` 的
  `str wzr, [x3]` 写地址 0x1。
- 修复后：整型/浮点两形状 JIT 与解释器输出一致（4006 / 4001.5）；`n=1023` 边界
  通过；守卫直跑 PASS。
- 崩溃报告复查：`al_crash_*` 目录里 10 份对应本票的崩溃探针
  （p371g.al、variant.al、variant2.al、v_jit_storef.al）全部重跑 rc=0，不再产生
  崩溃报告。
- 聚焦回归：`bash tests/run.sh --only jit` 88 项中 86 过，仅剩两张与本修复无关、
  独立立案的 RED 守卫（异常重放、跨协程全局重绑重放），零意外失败。
- 平台维度（2026-12-19 批 1 bundle 验证轮）：Windows x64（MSVC）实机构建 rc=0，
  守卫 `test_jit_receiver_attr_store.al` PASS（原 MSVC 形态不触发的差异随之收敛）；
  守卫复跑同时覆盖 #519/#520/#521/#522/#524/#530/#533 的守卫，除两守卫的场景前提
  问题（见各自 tofix 档案）外全部 PASS。Linux x86_64（gcc）构建被宿主
  libssl-dev 缺失阻塞（CMake configure 失败，与审计轮 O-4 记录同源），本票在
  gcc 构建下原为双形状 SIGSEGV，待宿主补装 libssl-dev 后补跑。

## 审计方验收记录（2026-12-30）

守卫 `tests/jit/test_jit_receiver_attr_store.al` 在 JIT 开启与 `-j=disable` 两种模式下通过。
