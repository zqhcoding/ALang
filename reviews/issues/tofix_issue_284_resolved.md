# tofix_issue_284 — 融合局部加法矩阵补 bytes 分支（三处分发副本 + 语义对齐）

- **对应 issue**: `issue_284_arith_add_local_missing_bytes_20261113.md`
- **状态**: **resolved（2026-11-13 红方修复 + 聚焦回归全绿）**：复现守卫
  `test_bytes_self_concat.al` 转绿（fresh-target / 自引用重赋值 / 复合 `+=` /
  str 自拼接 + 新增 const-RHS、list+bytes、eval 语境、JIT 热循环四组）+
  聚焦套件 `--only operators,jit,string,array,builtin,error,class,coroutine,
  functions,module,list,dict,control_flow,exception --spec` 四轮
  644/644、644/644、643/643、176/176 全绿，零跨轮不一致
- **修复提交**: `0521132b` fix(vm): teach the fused local add the bytes branch
- **日期**: 2026-11-13

## 根因（矩阵漂移，非单点）

编译器对 `x = x + y` / `x += y`（目标≡左操作数，均为局部变量）发射类型无关的
融合指令 `Inst_ArithAddLocal`（ArithLocalFusionPass，编译期不做类型证明），因此
**该指令的运行期类型矩阵必须与栈式 `InstBinaryAdd` 完全一致**。实际矩阵在
bytes+bytes 处缺支，落入最终 else 抛 TypeError；而 fresh-target 形式
（LoadLocal/LoadLocal/BinaryAdd/StoreLocal 未融合）走栈式路径正常拼接——
同一对操作数、两种结果。

实现中共有**三份**加法类型矩阵副本（本次审计确认），漂移面不止票据实测的一处：

| 分发副本 | 位置 | 服务语境 | bytes+bytes | 混合 str+非 str |
|---|---|---|---|---|
| `InstBinaryAdd`（栈式，参照系） | arith_compare.cc | 未融合的 `+` | ✓ | TypeError（§4.2 文案） |
| `do_hot_ArithAddLocal`（热路径内联） | slice.cc | **主解释器**（一切 ALang 代码经 RunCoroSlice） | ✗（票据命中点） | TypeError ✓ |
| `InstArithAddLocal`（函数版） | fused.cc | eval()/嵌套回调/类初始化等次级分发环 | ✗ | **拼接**（漂移！） |
| `InstIncLocal`（常量复合族） | fused.cc | `x += <常量>` 融合（ArithAugLocalFusionPass 邻面） | ✗（`buf += b"..."` 报「IncLocal only supports int, float or string」） | TypeError ✓ |
| `InstBinaryAddConst` | fused.cc | 栈式 `a + <常量>` 融合 | ✓ | TypeError ✓ |

票据表格只覆盖了 `do_hot_ArithAddLocal` 面（`buf = buf + chunk` /
`buf += chunk` 局部 RHS）；审计实测另捕获两处同族面：

- `buf += b"xy"`（bytes **字面量** RHS）→ `TypeError: IncLocal only supports
  int, float or string, but got {bytes, bytes}.`；
- `lst += b"xy"`（list 追加 bytes 常量）→ `RuntimeError: unsupported constant
  type for list append.`（栈式 `lst = lst + b"xy"` 合法——InstBinaryAdd 列表
  分支接受任意元素类型）。

另确认一处**语义漂移**：fused.cc `InstArithAddLocal` 的混合 str+非 str 分支
（注释声称「Mixed-type += form」）实际执行**拼接**，与 SPEC §4.6.1（`+=` 即
`+` 的纯糖）矛盾；主解释器热路径与栈式路径均按 §4.2 拒绝。该分支仅在
eval()/嵌套回调语境可达，属潜伏的不一致（同一语句随分发环不同产生不同结果）。

## 修复内容（`0521132b`）

1. **`do_hot_ArithAddLocal`（slice.cc）**：补 bytes+bytes 分支——GcStrData
   slab 路由缓冲（与栈式 InstBinaryAdd bytes 路径同型，循环拼接复用缓冲）+
   `GcNew<GcBytes>` + `Slot::Bytes` 落目标槽。无 GcGuard：操作数为根可达的
   局部槽（同函数 str 分支同据），结果在 GcNew 后即刻发布，newborn net 覆盖
   分配-发布窗口；空 bytes（GetBytes() == nullptr）防御与栈式一致。
2. **`InstArithAddLocal`（fused.cc）**：补同一 bytes+bytes 分支（次级分发环
   副本保持矩阵一致）；混合 str+非 str 分支由拼接改为 TypeError（文案与
   slice.cc:877 逐字一致），注释指明 §4.2/§4.6.1 依据。
3. **`InstIncLocal`（fused.cc）**：补 `SlotBytes + ConstType_bytes` 分支
   （常量侧直接消费 `cons.value.str`/`strLen`，不经 ConvertConstType 中转，
   长 NUL 序列按 strLen 权威——与 `ConvertConstType` 的 strlen 回退守卫同型；
   函数级 GcGuard 覆盖分配窗口）；list 追加路径的常量转换补
   `ConstType_bytes`（经 ConvertConstType，栈式列表分支语义对齐）；
   末支文案更新为「int, float, string or bytes」。
4. **不改的邻面**（审计确认无漂移）：`InstArithSubLocal/MulLocal/DivLocal`
   与栈式 BINARY_OP 宏矩阵一致（均 int/float 四组合，str/bytes 两侧皆拒；
   文案差异为既有的消息质量面，不属本单类型矩阵范畴）；`InstBinaryAddConst`
   bytes 分支本就齐备；IncLocalInt/Float、Dec/Mul/DivLocal 常量族为编译期
   int/float 门控，无运行期漂移面；JIT `RecordArithLocal` 对非 int/float
   操作数 abort 转解释器（arith_local.3），bytes 形态天然回落到本次修复的
   热路径，无需 JIT 改动。

## 新增守卫（`tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al` 扩展）

票据 RED 四组之外新增四组断言：

- const-RHS 复合拼接：`acc += b"xy"` + `acc += b""`（空 bytes 不变），精确 hex；
- list 追加 bytes：`lst += b"xy"`（常量）与 `lst += chunkLocal`（局部）双形态；
- eval 语境：自引用 bytes 重赋值（含 len 断言）+ 混合 `sE += tE`（str+=int）
  必须拒绝（钉住本次语义对齐，防拼接行为回流）；
- JIT 热循环：2000 轮 `jitAcc = jitAcc + jitChunk`（触发 trace 录制 →
  arith_local.3 abort → 侧退出回热路径），len==4000 + 前缀内容逐字节断言。

## 验证

- 守卫三模式直跑全绿：默认（JIT on）、`--jit=enable`、`-j=disable`（纯解释器）；
- 聚焦套件 `--only operators,jit,string,array,builtin,error,class,coroutine,
  functions,module,list,dict,control_flow,exception --spec` 四轮：
  **644/644、644/644（单 worker）、643/643（强制并行）、176/176（stress）**
  全绿，Final Summary 零失败、零跨轮不一致（SPEC 镜像含于主轮）；
- GC 压力下的新分配点：bytes 自加/常量复合/list 追加各 3 万轮 churn，
  `AL_GC_THRESHOLD=2000` × {rc, full, M:N 双 worker} 三模式全过；
- clang-format 23.1.1 两份触碰 C++ 文件清洁（钩子门通过）。

## 余留观察（不属本单，记录待查）

- 栈式 BINARY_OP 宏与融合 Sub/Mul/Div 对 str 操作数的拒绝**文案**分叉
  （「only '+' is supported for string operation」vs「unsupported types for
  binary operation[-]」）——均 TypeError，语义一致，属 #71 消息质量线；
- 栈式 InstBinaryAdd / 融合 str 分支均无 2GB 拼接长度护栏（BINARY_OP 宏有
  BustConcatLength）——两副本相互一致，护栏缺口独立于本单，若立单应三副本
  一次补齐。
