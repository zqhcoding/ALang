# Issue #295 — [jit/recorder·中·open] list 下标加载在 JIT 轨迹录制中不可用（entity 类型守卫拒收 IR_PTR）

- **分类**: JIT / 轨迹录制器
- **风险**: **中**（list 下标读取永远走解释器慢路径，不产生性能回退，但该操作
  形状的优化能力为零；且守卫条件与语义目标（"实体+下标均为 int 才可录制"）
  名不符实，容易在后续维护中被"顺手修掉"而引入真实缺陷）
- **日期**: 2026-11-19
- **状态**: **resolved（2026-11-25 前置能力补齐后解锁）**——两类前置均已落地：
  1. **元素类型守卫**：复查发现 int/float 两条编译路径的 NaN-box 标签守卫已在位
     （int 的 EmitIntTagGuard 覆盖堆框 int64 形态，float 的 top16 守卫覆盖 NaN 框非浮点
     与 0x7FFC 堆框）；解锁期间抓获并修复**历史 float-load deopt SEGV 的真身**——arm64
     float 路径的元素类型守卫用 EmitCmpRegImm 做 imm 比较，其 X16 scratch 毁掉了 X16 里
     的元素地址，随后的 `ldr d1, [x16]` 解引用立即数 0x7ffc（lldb 反汇编实证）；地址改
     由已死的 index 寄存器承载。
  2. **边界守卫**：两条后端的 int/float 加载路径原缺重放期边界复查（录制时查、重放不查，
     缩容/改绑短列表即 OOB）——补元素地址对 vector end 指针的无符号比较（负索引回绕同捕），
     end 指针经 `elementsSizeOff`（elementsDataOff + 字长）在数据指针加载前先行捕获。
  录制器封条解除（IR_PTR 实体 + IR_INT 下标），恢复 pc 改用与 string/dict 路径一致的
  栈中性 SafeResumePc。守卫 `tests/jit/test_list_subscript_record.al`（稳态 int/float
  列表、float→int 与 int→object 类型翻转、缩容入解释器 IndexError 语义，配 .jitdump
  录制覆盖 + .jitoff 等价双臂）；jit 类目 67/67 ×3（arm64 macOS）+ 67/67 ×3（x86_64
  Linux gcc）双架构全绿。
  后续收尾：双下标同实体形态（`lst[0] + lst[1]`）在合并 trace 下暴露加载链的
  操作数寄存器复用崩坏（ASan 构建 SIGSEGV，lldb 实证第一段加载把实体寄存器写成
  begin 指针后第二段按实体解引用）——录制器增 subscriptOperandRefs_ 消重，复用
  先前操作数引用的 shape 保守放弃录制退回解释器（语义无损），单下标热循环形态
  （覆盖面主体）仍正常编译；ASan 构建上 jit+class+cache 131/131 ×3、gc 七模式
  轮全绿复核通过。

## 现象（实测）

`lang/c/jit/trace_recorder.cc` 的 `load_subscript` 录制分支对 ENTITY 要求
`IR_INT`（`entityRef.type != IR_INT || idxRef.type != IR_INT` 即 Abort）。
list 对象的 IR 引用是 `IR_PTR`，因此该守卫永远不通过——**任何 list 下标读取
都无法进入轨迹录制**，每次都在 `Abort("load_subscript.7")` 处侧退出回解释器。
该路径自引入以来从未可录制（录制能力从未激活过）。

影响面：
- list 元素读取在热循环中无法被 JIT 覆盖（`a[i]` 形状永远解释执行）。
- 字典/字节串等其他容器的下标录制能力同样被该单一守卫阻断或未设计。
- 无正确性风险：不可录制即不生成错误代码，仅损失优化机会。

## 根因方向

守卫把"实体必须是 int"当作可录制性的代理条件，这是早期为规避两类未验证
缺陷而设的临时封条，从未回头解锁：

1. **float-load deopt 崩溃**：arm64/x86 编译出的 float 元素加载路径在
   从未执行过的代码里 SEGV（deopt 时崩溃），说明下标编译路径缺少元素类型
   运行时校验。
2. **int-load 缺元素类型守卫**：int 元素加载路径完全没有运行时元素类型
   检查，类型翻转（int ↔ float ↔ 对象）时会产生错误结果。

## 解锁前置（两个都做完才能打开 IR_PTR 实体录制）

- 为所有下标编译路径补元素类型运行时守卫（含 float/int 双路径），并在
  两种架构上验证 deopt 安全。
- 用类型翻转压力用例（`tests/jit/test_subscript_type_flip.al` 语义锁的
  扩展）验证录制→编译→侧退出全链路。

## 复现

```bash
al tests/jit/test_jit_trace_basic.al   # 或任意含 list 下标热循环的用例
AL_JIT_TRACE_DUMP=1 al tests/jit/test_subscript_type_flip.al
# 录制 dump 中可见 load_subscript 形状恒 Abort("load_subscript.7")
```

语义锁测试：`tests/jit/test_subscript_type_flip.al`（固定"不可录制"期间
的解释器语义不变性）。
