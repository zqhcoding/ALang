# Issue #513: [语言运行时/高] 前循环绑定过的名字在后续循环体重绑并被闭包捕获后读到 void

- **分类**: 语言运行时（编译器捕获登记：方法调用接收者捕获路径 + 前向捕获记录回填）。
  块级绑定捕获语义违例：闭包把捕获的绑定读成 void，调用其方法抛 TypeError。
- **风险**: 高。触发形状在真实代码里常见（同一函数里两个循环体用同一个局部名，第二个
  循环把名字装进闭包回填/回调）：下游 AUI 的 `aui/widget/declarative.al`
  `_UpdateForm`（第一个循环做重建判定、第二个循环重绑 `nf` 并把
  `function (value) { return nf.Validate(value) }` 存进 Form 的校验器表）命中，
  任何"字段值变化 → 触发校验器"的路径在定义帧退出后调用闭包即崩。下游
  FreeExchange 的声明式设置对话框单测在加载后第一次 flush 崩溃。
- **日期**: 2026-12-18
- **状态**: tofix（2026-12-18 开发方修复，待审计方验收）

## 症状

闭包捕获的名字在定义函数返回后读到 void：

```
TypeError: expected object or string slot for CallMethod, got: void
        return b.Check(x)
Stack trace (most recent call first):
  at __anon_5 (test_rebound_loop_binding_capture_void.al:46)
  at <main> (test_rebound_loop_binding_capture_void.al:54)
```

## 复现

守卫用例（均已入库）：

- `tests/SPEC/6_functions/5_nested/test_rebound_loop_binding_capture_void.al`
  ——赋值在闭包之前（链命中可捕获的形状）；
- `tests/SPEC/6_functions/5_nested/test_forward_capture_rebound_loop_binding.al`
  ——赋值在闭包之后（真前向捕获的形状，修复会话新增）。

```bash
al tests/SPEC/6_functions/5_nested/test_rebound_loop_binding_capture_void.al
al tests/SPEC/6_functions/5_nested/test_forward_capture_rebound_loop_binding.al
```

核心形状（同一函数内：循环 1 体内首次绑定名字 `b`；循环 2 体内重绑 `b` 并捕获进闭包；
函数返回后调用闭包）：

```al
class Box {
  n = 0
  function Init(n) { this.n = n; return this }
  function Check(x) { return x >= this.n ? "ok" : "bad" }
}

function Build() {
  fns = []
  for i : range(3) {
    b = Box().Init(i)          # 循环 1 体内首次绑定 b（块级绑定，循环出口死亡）
    if b.n < 0 { print("never") }
  }
  for i : range(3) {
    b = Box().Init(i + 10)     # 循环 2 体内重绑 b
    fns.append(function (x) {  # 闭包捕获 b
      return b.Check(x)
    })
  }
  return fns
}

fns = Build()
r = fns[0](2)                  # 定义帧退出后调用：修复前读到 void，抛 TypeError
```

对照形状（均正常，可作回归边界）：

- 名字只在捕获它的那个循环体里首次绑定（无前循环重绑）——逐轮隔离正常，各闭包读到
  自己那一轮的值；
- 普通名字读（属性读 `b.n`）在同形状下一直正常——判别变量不是"是否前循环重绑"
  本身，而是"捕获走哪条编译路径"（见根因）。

## 环境

- macOS arm64 构建机；部署二进制 `output/bin/al`（2026-12-18 09:11 构建，
  干净树 `a13138a56` 重编译，无本地改动）。
- 关闭字节码缓存（`--bytecode-cache=disable`）与清空入口目录 `.alc` 后仍复现
  （排除陈旧缓存）；`AL_JIT=0` 与 `AL_MEM_DEBUG=1` 下均复现（排除 JIT 融合路径
  与调试分配路径）。

## 预期与实际

- 预期：SPEC §3.4——被闭包捕获的块级绑定随闭包存活（值生命周期延长到闭包消亡）；
  循环回边对"体内捕获的绑定"逐轮关闭（与 for-in 元素绑定同一机制），每个闭包读到
  创建那一轮的最终值。
- 实际：该形状下闭包读到 void，调用其方法抛 TypeError。

## 定位证据（修复会话复核）

发现单原假设（回边逐轮关闭集合与循环出口清除判定漏掉重绑槽位）经字节码转储证伪：
最小复现的编译产物里回边 `CloseSlotUpvalue 9 (b)` 已按轮发射，循环出口也未把槽位 9
当未捕获清除（只清 `i` 的槽位 6）——编译器的 body-owned 登记、captureLog、名字前向
捕获集合在该形状下全部正确。真正的机制在捕获登记路径本身：

1. **判别实验一（读法判别）**：同一闭包同一捕获，普通属性读 `b.n` 返回正确值
   （10/11），方法调用 `b.Check(x)` 读到 void——差别只在接收者解析路径。
2. **判别实验二（槽位判别）**：循环 1 里加一个捕获 `b` 的闭包把槽位 4 保活（延迟
   循环清除不清已捕获槽位），再跑同形状：方法调用闭包三个全部返回循环 1 最后一轮的
   `Box(n=2)`（`Check(2)` = "ok"/"ok"/"ok"），而普通读闭包逐轮隔离正常（0/1/2）
   ——方法调用闭包绑定的确实是循环 1 的死槽位，不是循环 2 的槽位。
3. **源码机制**：方法调用接收者解析（`expr_call.cc` 接收者分支）先查前向局部捕获：
   只要名字出现在外围函数体任何更晚的赋值目标里（前向预扫描集合），即使此刻作用域链
   仍映射该名字（按槽位捕获可行），也走 `PropagateFreeVar(name, fwdDepth, -1, ...)`
   生成 RuntimeLookup 记录。普通名字读路径（`expr_name.cc`）是链命中优先，只有链
   未命中才前向捕获——两条路径顺序不一致，接收者路径是唯一的例外。
4. **运行时放大**：RuntimeLookup 记录在闭包创建时走 `BindUpvalueByName` 名字搜索：
   编译期最终符号表里块级绑定的映射项已被块出口擦除 → 回退到符号池扫描 → 取**第一个**
   同名池条目 = 前一轮循环的死槽位（该槽位在循环 1 出口已被 ClearSlot 置 void，且
   回边的 CloseSlotUpvalue 只对槽位 9 发射，死槽位的 open upvalue 跨轮去重共享，
   帧退出 `CloseUpvaluesForFrame` 把 void 发布进闭包）→ 闭包读到 void。发现单的
   VM 插桩跟踪（多轮闭包共享同一 open upvalue、关闭时值为 void）与此完全吻合。
5. **第二形状（真前向捕获）**：赋值在闭包之后时链确实未命中，RuntimeLookup 记录
   属于设计内路径；但重绑块级名字在运行时的名字搜索同样有歧义（池里多个同名条目，
   映射项已擦除），扫描命中死槽位 → 闭包永远看不到后续赋值写入的值（实测
   `LoadAttr` 读 void 抛 TypeError）。此形状由新增守卫用例覆盖。

## 修复内容（开发方，2026-12-18）

1. **接收者捕获顺序对齐普通读路径**（`expr_call.cc`）：接收者解析先查作用域链，
   链命中（深度 > 0、非类作用域、命中项为真实局部）时按槽位登记捕获；仅当链未解析
   （名字是更晚赋值才创建的前向局部）才走前向捕获。链命中分支复用预查询结果。
2. **前向捕获记录回填**（`compiler.h` / `symbols.cc` / `stmt_assign.cc` /
   `stmt_class.cc`）：前向捕获登记时（`PropagateFreeVar` 的 symIndex < 0 分支）把
   直接后代闭包作用域的 RuntimeLookup 记录登记为待回填项（按定义方代码为键）。后续
   赋值创建绑定时（`RegisterBlockOwned`，覆盖普通赋值/预绑定/多目标赋值/类型声明/
   for-in 元素/catch 绑定/复合赋值全部建绑定点）把等待中的记录改写为
   `EnclosingLocal(槽位)`，运行时不再做有歧义的按名搜索。函数体编译结束处清理未
   回填项（名字始终未绑定则保持原 RuntimeLookup 行为，且不跨代码泄漏）。
   记录随既有 freeVarSources 序列化格式进 `.alc`，缓存往返无需格式变更。
3. VM 侧无改动；`lang/api/lang_module.h` 无改动。

## 验证记录（开发方，2026-12-18，macOS arm64）

- 两个守卫用例转绿（源码编译与 `.alc` 缓存加载两种方式均 PASS，退出码 0）；
- 判别实验复跑：保活槽位实验中方法调用闭包由 "ok/ok/ok"（死槽位）转 "bad/bad/bad"
  （逐轮隔离）；int+对象混合捕获形状 `fns0(10)=true / fns1(10)=false`（逐轮隔离）；
- 聚焦套件 `bash tests/run.sh --only functions,class,coroutine,builtin --spec
  --double --fresh`：两轮各 396/396，零失败，无跨轮不一致，Overall PASS；
- 待审计方验收：AUI 全套件 + bench，FreeExchange 声明式设置对话框单测
  （`ut_settings_form.al`）——其 `_UpdateForm` 校验器闭包即本单形状的真实用例。
