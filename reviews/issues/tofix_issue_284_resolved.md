# tofix_issue_284 — 融合局部加法矩阵补 bytes 分支（三处分发副本 + 语义对齐）

- 对应 issue: `issue_284_arith_add_local_missing_bytes_20261113.md`
- 状态: resolved。2026-11-13 红方修复，聚焦回归全部通过。复现守卫
  `test_bytes_self_concat.al` 转绿（fresh-target / 自引用重赋值 / 复合 `+=` /
  str 自拼接 + 新增 const-RHS、list+bytes、eval 语境、JIT 热循环四组）+
  聚焦套件 `--only operators,jit,string,array,builtin,error,class,coroutine,
  functions,module,list,dict,control_flow,exception --spec` 四轮
  644/644、644/644、643/643、176/176 全绿，零跨轮不一致
- 修复提交: `0521132b` fix(vm): teach the fused local add the bytes branch
- 日期: 2026-11-13

## 根因（矩阵不一致，不是单点问题）

编译器对 `x = x + y` / `x += y`（目标就是左操作数，而且都是局部变量）发射类型无关的
融合指令 `Inst_ArithAddLocal`（ArithLocalFusionPass，编译期不做类型证明）。因此
这条指令的运行期类型矩阵必须与栈式 `InstBinaryAdd` 完全一致。实际矩阵在
bytes+bytes 处缺一个分支，落到最后的 else 抛 TypeError；fresh-target 形式
（LoadLocal/LoadLocal/BinaryAdd/StoreLocal，未融合）走栈式路径能正常拼接。
同一对操作数得到两种结果。

实现中一共有三份加法类型矩阵副本（本次审计确认）。不一致的位置不止 issue 单实测的那一处：

| 分发副本 | 位置 | 服务语境 | bytes+bytes | 混合 str+非 str |
|---|---|---|---|---|
| `InstBinaryAdd`（栈式，参照系） | arith_compare.cc | 未融合的 `+` | ✓ | TypeError（§4.2 文案） |
| `do_hot_ArithAddLocal`（热路径内联） | slice.cc | 主解释器（一切 ALang 代码经 RunCoroSlice） | ✗（issue 单命中点） | TypeError ✓ |
| `InstArithAddLocal`（函数版） | fused.cc | eval()/嵌套回调/类初始化等次级分发环 | ✗ | 拼接（不一致） |
| `InstIncLocal`（常量复合族） | fused.cc | `x += <常量>` 融合（ArithAugLocalFusionPass 相邻路径） | ✗（`buf += b"..."` 报「IncLocal only supports int, float or string」） | TypeError ✓ |
| `InstBinaryAddConst` | fused.cc | 栈式 `a + <常量>` 融合 | ✓ | TypeError ✓ |

issue 单里的表格只覆盖了 `do_hot_ArithAddLocal` 这条路径（`buf = buf + chunk` /
`buf += chunk`，RHS 是局部变量）。审计实测另外捕获两处同类问题：

- `buf += b"xy"`（RHS 是 bytes 字面量）→ `TypeError: IncLocal only supports
  int, float or string, but got {bytes, bytes}.`；
- `lst += b"xy"`（list 追加 bytes 常量）→ `RuntimeError: unsupported constant
  type for list append.`。栈式写法 `lst = lst + b"xy"` 是合法的，因为 InstBinaryAdd 的列表
  分支接受任意元素类型。

还确认了一处语义不一致：fused.cc 的 `InstArithAddLocal` 在混合 str+非 str 分支
（注释声称「Mixed-type += form」）实际执行拼接，与 SPEC §4.6.1（`+=` 就是
`+` 的语法糖）矛盾。主解释器热路径和栈式路径都按 §4.2 拒绝。该分支只有在
eval() 或嵌套回调语境才会走到，是一处潜伏的不一致：同一条语句在不同的分发环里会产生不同结果。

## 修复内容（`0521132b`）

1. `do_hot_ArithAddLocal`（slice.cc）：补上 bytes+bytes 分支。用 GcStrData
   slab 的路由缓冲（与栈式 InstBinaryAdd 的 bytes 路径同型，循环拼接时复用缓冲），再
   `GcNew<GcBytes>`，用 `Slot::Bytes` 写入目标槽。这里不需要 GcGuard：操作数是根可达的
   局部槽，与该函数 str 分支的理由相同；结果在 GcNew 之后立即发布，newborn 集合覆盖
   从分配到发布的窗口。空 bytes（GetBytes() == nullptr）的防御与栈式一致。
2. `InstArithAddLocal`（fused.cc）：补同一个 bytes+bytes 分支，让次级分发环的副本
   保持矩阵一致。混合 str+非 str 分支从拼接改为 TypeError，文案与
   slice.cc:877 逐字一致；注释写明 §4.2/§4.6.1 依据。
3. `InstIncLocal`（fused.cc）：补 `SlotBytes + ConstType_bytes` 分支。
   常量侧直接消费 `cons.value.str`/`strLen`，不经过 ConvertConstType 中转；含 NUL 的长序列以
   strLen 为准，这与 `ConvertConstType` 的 strlen 回退守卫同型；函数级 GcGuard 覆盖分配
   窗口。list 追加路径的常量转换补 `ConstType_bytes`（经 ConvertConstType，与栈式列表分支的
   语义对齐）。最后一个分支的文案改为「int, float, string or bytes」。
4. 不改动的相关路径（审计确认没有不一致）：`InstArithSubLocal/MulLocal/DivLocal`
   与栈式 BINARY_OP 宏的矩阵一致，都是 int/float 四种组合，str 和 bytes 两侧都拒绝。
   文案差异属于既有的消息质量问题，不在本单的类型矩阵范围内。`InstBinaryAddConst`
   的 bytes 分支本来就齐备。IncLocalInt/Float、Dec/Mul/DivLocal 常量族在编译期就按
   int/float 门控，运行期没有不一致的可能。JIT 的 `RecordArithLocal` 遇到非 int/float
   操作数会 abort 转解释器（arith_local.3），bytes 形态自然回落到本次修复的热路径，
   不需要改 JIT。

## 新增守卫（`tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al` 扩展）

在原 issue 单 RED 的四组之外，新增四组断言：

- const-RHS 复合拼接：`acc += b"xy"` 与 `acc += b""`（空 bytes 保持不变），校验精确 hex；
- list 追加 bytes：`lst += b"xy"`（常量）与 `lst += chunkLocal`（局部）两种形态；
- eval 语境：自引用的 bytes 重赋值（含 len 断言），以及混合 `sE += tE`（str+=int）
  必须被拒绝。这一组固定本次语义对齐的结果，防止拼接行为重新出现；
- JIT 热循环：2000 轮 `jitAcc = jitAcc + jitChunk`，会触发 trace 录制，随后
  arith_local.3 abort、侧退出回到热路径。断言 len==4000，并逐字节检查前缀内容。

## 验证

- 守卫三模式直跑全绿：默认（JIT on）、`--jit=enable`、`-j=disable`（纯解释器）；
- 聚焦套件 `--only operators,jit,string,array,builtin,error,class,coroutine,
  functions,module,list,dict,control_flow,exception --spec` 四轮：
  644/644、644/644（单 worker）、643/643（强制并行）、176/176（stress）
  全部通过，Final Summary 零失败、零跨轮不一致（SPEC 镜像含于主轮）；
- GC 压力下的新分配点：bytes 自加、常量复合、list 追加各 3 万轮 churn（反复创建并丢弃对象），
  在 `AL_GC_THRESHOLD=2000` 与 {rc, full, M:N 双 worker} 三种模式下全部通过；
- 用 clang-format 23.1.1 检查两份改动的 C++ 文件，格式干净（钩子门通过）。

## 遗留观察（不属于本单，记录待查）

- 栈式 BINARY_OP 宏与融合的 Sub/Mul/Div 在拒绝 str 操作数时用的错误文案不一致
  （「only '+' is supported for string operation」对「unsupported types for
  binary operation[-]」）。两者都是 TypeError，语义相同，属于 #71 的消息质量范围；
- 栈式 InstBinaryAdd 和融合的 str 分支都没有 2GB 的拼接长度护栏（BINARY_OP 宏有
  BustConcatLength）。这两个副本彼此一致；护栏缺口独立于本单，如果另立一单应当
  把三个副本一次补齐。
