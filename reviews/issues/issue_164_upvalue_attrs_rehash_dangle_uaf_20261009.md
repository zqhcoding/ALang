# Issue #164 — [VM/内存安全·致命] FindLoadedName 把模块 attrs 桶内指针交给开放 upvalue：Rehash 后悬垂读写（#141 写者类确定性复现 + ASan 双向实锤）

- **分类**: VM 内存安全（attrs 桶存储 × 开放 upvalue 生命周期）
- **风险**: **致命**（release 静默堆腐蚀 + 延迟野指针崩溃；ASan 下 heap-use-after-free
  读/写双向报告；写值完全受控——即 #141 追踪的 slab 陈旧写者，本单将其从
  「一次性下游现场」变为 30 行确定性复现）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×2 轮绿 + Rehash 压力面全量套件）。原记录 2026-10-10：非帧存储捕获改走闭包 cell，attrs 桶指针不再进入开放 upvalue；守卫转绿，详见文末修复记录）

## 现象（实测）

### 形态与步骤（release，30 行）

```al
# fixture 模块 upvalue_attrmod.al：
func makeProbe() {
    x = 1
    class Probe {
        get = func() { return x }
        set = func(v) { extern x; x = v; return v }
    }
    return Probe
}
# 驱动：
setattr 洪流使模块 attrs 涨过 1024 桶（数组 32KB，malloc 桶位）
mod.x = 100                          # 动态模块属性（symbolIndexFlat miss）
p = mod.makeProbe()()                # 定义函数已返回 → 捕获落 attrs 桶内 Slot*
p.get()                              # -> 100（捕获证人：别名到模块属性）
p.set(7); mod.x                      # -> 7（写穿透到模块属性）
setattr 再插 1200 个唯一键           # Rehash：旧 32KB 桶数组释放回 malloc
p.get()                              # -> <invalid>（悬垂读，release 静默脏值）
```

### ASan（heap-use-after-free，读与写分别捕获）

```
==ERROR: AddressSanitizer: heap-use-after-free on address 0x62d000010798
  READ:  VM::InstLoadUpvalue(long) vm.cc:20843            (p.get() after rehash)
  WRITE: VM::InstStoreUpvalue(long) vm.cc:20856           (p.set(v) after rehash)
freed by:
  FlatHashMap<...>::Rehash(unsigned long) flat_hash_map.h:210
  std::vector<Bucket, SlabAlloc<Bucket>>::~vector()
  SlabAlloc<...>::deallocate(...) gc.h:1081
  SlabAllocator::Free(void*, unsigned long) gc.h:179
```

- 写值受控（`p.set(0x7fffffffffff)` 即向已释放内存写任意 8 字节 NaN-box Slot）。
- 桶数组 ≤8192B 时经 SlabAlloc 回 **slab 池**（freelist/cache 复用）——与 #141
  下游崩溃签名（`Refill` 共享链野指针 / cache-pop 野指针 / `[SLABPOP]`/金丝雀
  命中面）完全同域；>8192B 回 malloc，ASan 直接可见（本复现采用该形态取证）。

## 复现测试用例

`tests/gc/test_gc_upvalue_module_attrs_dangle.al`（RED 守卫，已落盘）+
fixture `tests/gc/upvalue_attrmod.al`。判据语义中立（不断言别名 vs 按值捕获
的定案）：churn 前后 `p.get()` 必须稳定观察到捕获值（100→7），`p.set(9)` 后
`p.get() == 9`；当前 release 在 Rehash 后读到 `<invalid>` 断言失败（rc=1），
ASan 构建读点 abort（heap-use-after-free）。确定性，无并发依赖。

## SPEC 引用

- §6.7.1：读取外层变量「自动 upvalue」——upvalue 的生命周期契约应与被捕获
  存储一致；模块动态属性（§7 属性模型 / §21 模块命名空间）作为捕获源时无
  「指针稳定性」豁免记载。
- §22.3/§22.5（Slot/GC 引用计数与 GC）：堆对象存储被释放后不得再被解引用。
- §21.6/§21.7：模块命名空间 attrs 是 FlatHashMap 动态结构，SPEC 未授权任何
  调用方长期持有其内部存储指针。

## 源码证据（根因链，lang/c/vm/）

1. **捕获**：`InstDefineFunc` step-3（vm.cc:14796-14804）对未在当前帧/父闭包
   解析的自由变量调 `FindLoadedName`；后者在 symbolIndexFlat miss 时返回
   `frame.moduleObject->attrs.Find(internId)` 的**桶内 Slot\***（vm.cc:6982/7014，
   及方法接收者 attrs 路径 vm.cc:7006），交给 `FindOrCreateOpenUpvalue(foundSlot)`
   （vm.cc:6908-6923）——开放 upvalue 的 `stackPtr` 从此指进 FlatHashMap 桶数组。
2. **失效**：`FlatHashMap::Rehash`（flat_hash_map.h:200-210）`std::move` 旧桶数组
   并在作用域结束时销毁——`SlabAlloc::deallocate`（gc.h:1081）把整段桶内存
   释放（≤8192B 回 slab 池 / 超限回 malloc）。触发条件：`load_*2 >= buckets_`
   （flat_hash_map.h:195），即捕获后任意足量 attrs 插入。
3. **悬垂消费**：`InstLoadUpvalue`（vm.cc:20839-20844）`*uv->stackPtr` 读、
   `InstStoreUpvalue`（vm.cc:20846-20858）`*uv->stackPtr` 写——无任何重验证。
4. **次级失效向量（同族，无需 Rehash）**：`FlatHashMap::Erase` → `ShiftBack`
   （flat_hash_map.h:75-93/262-281）把值沿探测链在桶间搬移——被捕获槽位的
   值被搬走后原桶写 `V{}`，upvalue 与真值静默断链（正确性缺陷面）。
5. **触发条件组合**（为何常规测试未炸）：(a) 类属性闭包的自由变量是外层函数
   局部（编译期 freeVarNames）；(b) 实例化时定义函数帧已消亡（工厂返回类后
   再实例化）；(c) 该名字恰以动态属性存在于模块 attrs（跨模块 `mod.x = ...` /
   `setattr`，M:N 并行运行时 `SyncModuleAttr`（vm.cc:6855-6862）把 StoreGlobal
   全量写 attrs，worker 侧为常态）；(d) 之后 attrs 发生 Rehash。四条全中才显形
   ——下游 FreeAccess（模块化 + 动态属性注入 + 高频属性写）恰好全部命中。

## 与 #141 的关系（写者身份定案）

#141（open）追踪的「slab 堆内陈旧写 → 延迟 Refill/cache-pop 野解引用」写者
即本单捕获链：开放 upvalue 持 attrs 旧桶槽位 → Rehash 释放 → slab 桶位被复用
为 freelist/GcNew 对象 → `InstStoreUpvalue` 写入陈旧槽（NaN-box tag 字节 /
原始值字节，与 #137/#141 观测的指纹形态一致）→ 延迟显形于分配器。本单把
「写者未定位」推进为「确定性复现 + 写点 ASan 原位捕获（InstStoreUpvalue
vm.cc:20856）+ 受控写值」。#141 单内的白盒审计（2026-10-08）预测的正是本路径。

## 危害

- 长驻宿主（下游 TUI）按「动态属性注入 + 工厂类」模式使用即埋雷：release 下
  静默腐蚀已释放堆内存，延迟任意时间后以 freelist 野指针 / cache-pop 野指针
  崩溃（#141 两次下游现场形态），崩溃点与写点完全解耦、极难归因。
- 写值为语言级任意值（Slot 8 字节受控）——内存安全边界击穿。

## 修复方向（建议，需语义定案）

与 #141 审计方向一致，三选一：
- (c)（倾向，与 #141 单内评估相同）：`FindLoadedName` 的 attrs 路径禁止返回给
  开放 upvalue 捕获——回填模块帧 vars / 按值立即闭合（闭包值语义）；
- (b) 为模块动态属性引入稳定 cell 间接层（attrs 槶存 id → cell，upvalue 指 cell）；
- (a) 捕获即按值拷贝（放弃别名语义——当前别名行为 `p.set(7) → mod.x == 7`
  需同步定案文档化）。
- 无论选哪条，`ShiftBack` 搬移面需一并覆盖（或 attrs 捕获面整体消失后自然关闭）。
- 若 #163 采用「方法闭包 upvalues 绑定到方法帧」修复，方法调用面同样可达本
  写者（attrs 命中时方法闭包捕获 attrs 槽位），两单修复需协同回归。

## 修复记录（2026-10-10，采纳方向 (a)+(c) 混合：非帧源立即闭合成共享 cell）

### 设计（lang/c/vm/vm.cc / vm.h）

捕获分级：`FindLoadedName` 增加 `fromFrameVars` 出参，捕获点
（`InstDefineFunc` step-3）按来源分流——

1. **帧 vars 槽位**（真函数局部）：维持原开放 upvalue 路径（存活别名 +
   `CloseUpvaluesForFrame` 弹帧闭合），语义不变。
2. **非帧存储**（模块/对象 attrs 的 FlatHashMap 桶内槽位、names 表项）：
   一律改走新路径 `FindOrCreateCellUpvalue`——**捕获即快照**，创建
   `isClosed=true` 的 cell upvalue（heapValue 持捕获时值，永不进入
   openUpvalues_ 链，经 allUpvalues_ 链被 GC 照常追踪），**不再持任何
   桶内指针**。Rehash/Erase 失效面整体消失。

cell 共享：`Frame` 新增 `captureCells`（interned name id → Upvalue*，
帧级去重索引，持一次 retain、销毁时释放）。同一次类初始化帧执行期创建的
兄弟闭包（如 `get`/`set`）共享同一 cell——守卫要求的读写一致性
（`p.set(7)` 后 `p.get()==7`）由此成立；不同实例化各自建帧、各自快照
当时的属性值。`PushFrame` 复位 `captureCells`（帧槽复用不泄漏上一次
调用者的 cell 引用；存续闭包自有 retain，cell 生命周期独立于帧）。

### 语义定案（同步文档化）

- 非帧源捕获为**实例化时快照**（值语义）：捕获后对源属性（`mod.x = ...`）
  的后续写不再影响已捕获绑定；此前（悬垂状态下）观测到的别名行为
  （`p.set(7) → mod.x == 7`）随之失效，该别名未在 SPEC 任何条目承诺，
  且其实现正是本单的 UAF 写者。
- 同一次实例化内兄弟闭包共享 cell（get/set 互通）——SPEC §6.7.1
  「自动 upvalue」在非帧源上的合理延伸。
- 帧源（函数局部）捕获语义完全不变（存活别名 + 弹帧冻结）。

### 验证

- 守卫 `tests/gc/test_gc_upvalue_module_attrs_dangle.al` release 与 ASan
  双构建转绿（此前 ASan 在读点/写点 heap-use-after-free abort，写点
  InstStoreUpvalue 即本单写者）。
- #163 的方法分派绑定修复使方法调用面可达同一捕获链，两守卫
  （class/gc）同轮回归全绿；gc,class,class/cross_module_import,
  functions,exception,error 六类 266×2 轮全绿（含 trap-churn 带环境
  6/6、event-bus churn）。
- 排障注记：排 verification 时发现的「trap 模式（AL_SLAB_TRAP=1）在
  ASan 构建下启动即 SIGBUS」为**既有问题**——已在基线二进制（修复前
  提交）上复现同型崩溃；另注意 `build.sh -i` 会沿用 ASan 缓存配置
  （脚本有警告），增删验证必须在干净 release 构建上进行。
