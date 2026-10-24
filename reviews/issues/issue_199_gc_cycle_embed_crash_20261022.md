# 199 — [vm/gc/高] 候选式环收集器（AL_GC_CYCLE=1）在嵌入宿主（apy/python）路径的堆损坏：候选驱动轮次下的 double-free/野写

- **类别**: VM 运行时（GC 环收集器 × safepoint 屏障 × 嵌入宿主生命周期）
- **风险**: **高**（环收集器暂无法转正为默认；崩溃形态为堆元数据破坏，噪声大、定位成本高）
- **日期**: 2026-10-22
- **状态**: tofix（2026-10-23：TLS teardown 崩溃已修复 `SetEmbedTeardown`，看护用例 tests/ut/gc_cycle_embed 常驻；**默认翻正已落**——"翻正阻塞"节的弱持有审计由后续 data-release 批次（data-struct real refs / sound newborn registry / dead-ref forensics 等）完成收口，环收集器已默认化（gc.h "DEFAULT IS THE CYCLE COLLECTOR"），全量门禁 4 轮 1192+1169+261+41 零失败含该看护 UT。2026-10-24 红方状态同步，待蓝军按单内复现表验收）

## 现象（实测）

`AL_GC_CYCLE=1` 且候选缓冲驱动 safepoint 轮次运行时，apy/python 嵌入路径
（`@jit` 单函数编译 + `LANG_API_Run`，pybind 宿主）在 **VM 析构阶段**以
SIGBUS/KERN_PROTECTION_FAILURE 崩溃，复现率约 2/3（与时序相关；lldb/ASan/
`MallocStackLogging` 下被时序掩盖，`AL_MEM_DEBUG=1` 取证层下同样被掩盖）。

关键证据（macOS `.ips` + `AL_CRASH_FORENSICS=1` 自装 FP 链）：

```
termination: EXC_BAD_ACCESS / SIGBUS, KERN_PROTECTION_FAILURE at 0x...c4108
  libsystem_malloc.dylib  mfm_free +624/+884          ← free() 元数据写命中已释放/受保护页 = double free
  liblang.dylib  lang::parser::ModuleLoader::~ModuleLoader() +188
  liblang.dylib  lang::vm::VM::~VM() +3556/+4708
  _py.so  __shared_ptr_emplace<DALangPy>::__on_zero_shared()
  ... exit
```

- 崩溃点恒为 `~VM` 成员/内联析构中的 `free()`（Code 缓冲、ModuleLoader map 节点等 malloc 侧内存），每次崩溃 fault 地址页内偏移恒为 `0x108`（同一尺寸类 chunk 的二次释放形态）
- 崩溃窗口在轮请求之后：`HandleGcThreshold` 请求一发即崩；**仅缓冲候选不发请求则稳定通过**（对照实验 K vs L）
- 空 `CycleRound` 轮体（仅 BeginSweep/EndSweep 握手）同样崩溃 → 损坏窗口在**轮窗口本身**（`sweeping_=true` 期间 mutator 销毁级联 defer 进 EndSweep 排水）而非环扫描/岛释放个体路径
- ALang 测试面（含 gc/coroutine 全类目、stress、`--double`）同配置全程干净；纯 AL 复现失败，仅嵌入宿主复现

## 排除项（已二分定位）

| 隔离项 | 结果 |
|---|---|
| 仅 GcRef birth-pin ticket（无候选） | 通过 |
| 仅候选缓冲 flag 写 / TLS 批 / splice（无请求） | 通过 |
| + 轮请求（任意轮体：环轮 / FULL 轮 / 空轮） | **崩溃** |
| 数据子结构 attach pin（Set*Data GcRef） | 非病因（FULL 模式下挂靠 pin + 轮屏障延迟释放为必需且稳定） |
| 新生儿 birth-pin/prune、temp-root pin | 与本崩溃无关（独立二分均通过） |

## 根因方向（嫌疑排序）

1. **轮窗口（`sweeping_` gate）× 嵌入宿主销毁级联的交互**：轮期间 `GcUnref` 归零销毁 defer 进 `EndSweep` 排水；嵌入路径的销毁级联（pybind 宿主持有的 LangSlot 资源、finalizer、`s_freedLangResources` 释放序）在 defer/排水窗口中存在**二次释放或跨释放序**——`EndSweep` 排水的 skip 集（`sweepBuffer_`）在环轮/空轮下不含被 defer 的对象，`refcount != 0` 跳过条件不足以覆盖嵌入侧释放序
2. 弱持有注册表在环模式下的 rc==0 出生语义差（`moduleCache_`/`nativeModuleCache_`/`CallResultRetainers` 等在 FULL 模式靠 mark 保活的持有面，环模式依赖真实引用——持有人审计（2c）未完成即转默认被叫停的直接原因）
3. mfm_free 的 double-free 形态与 `Code::~Code`/`ModuleLoader::~ModuleLoader` 恒定崩溃点提示编译期对象生命周期与轮窗口的交错（编译先于 Run，但 ModuleLoader 由 VM 持有至析构）

## 复现（当前树）

```bash
# 稳定复现（约 2/3 次崩溃；退出码 138）
AL_GC_CYCLE=1 AL_GC_THRESHOLD=1000 PYTHONPATH=build/py:py/python \
  /opt/homebrew/bin/python3 py/python/check_api.py
# 自装取证栈（故障地址 + liblang slide + FP 链，配合 atos -l <slide>）
AL_CRASH_FORENSICS=1 AL_GC_CYCLE=1 AL_GC_THRESHOLD=1000 \
  PYTHONPATH=build/py:py/python /opt/homebrew/bin/python3 py/python/check_api.py
# 基线对照：同命令去掉 AL_GC_CYCLE=1 稳定通过
```

## 修复方向

1. 完成持有者审计（边/引用对应表）：所有"FULL 模式靠 mark 保活"的注册表在环模式下必须持真实引用或显式弱语义
2. `EndSweep` 排水的 skip 判定强化：环轮/空轮下以轮内实际处置集（岛 ∪ 已释放）为准，嵌入侧 defer 条目全量校验
3. 按上述二分矩阵继续：轮请求 × 轮体形态 × 宿主线程（pool/exec）三维矩阵收敛
4. 转正判据：apy 路径 + mem_suite + 全量套件在 `AL_GC_CYCLE=1` 下多轮全绿，且 gc 基准行不低于 FULL 模式

## 解决记录（2026-10-23）

**根因**：收集器的三个线程局部批次（候选缓冲/新生儿注册表/数据释放表）为
function-local `static thread_local` 向量，其 TLS 析构在主线程退出阶段先于
`__cxa_finalize` 中的 VM 析构执行；`~VM` 的槽释放触发
`GcUnrefImpl -> BufferCandidate`，访问**已析构**的批次向量（陈旧控制块 →
double free/野写，malloc 堆元数据被破坏，后续任意分配/释放以 SIGBUS 显形）。
嵌入路径之所以暴露：apy/pybind 的 VM 恰在 exit() 静态析构窗口销毁。

**定位路径**：apy 复现 → 纯 C++ 嵌入驱动（排除 Python，`tests/ut/gc_cycle_embed`
前身）→ libgmalloc 确定化 → `.ips` 栈直接命中 `BufferCandidate`（TLS 向量）。

**修复**：`GcCollector::SetEmbedTeardown()`（~VM 入口置位，sticky）——
`GcUnrefImpl` 跳过候选捕获；新生儿注册与数据释放 detach 在 teardown 期间绕过
TLS 批次直推互斥表。此时整堆正在批量销毁，收集本无意义。

**验证**：嵌入驱动 exit 变体 20/20 干净（修复前 9/12 崩溃）；apy 循环 20/20；
fork 看护 0/8；环收集器翻正为默认后全量验收见 baselines/提交记录。

## 翻正阻塞（2026-10-23，默认翻正尝试实测）

TLS 崩溃修复后短暂翻正默认收集器，全量套件暴露两处**既有弱持有缺陷**被环模式的
正确 RC 释放引爆（FULL 模式靠 mark/宽限掩蔽）：

1. `tests/io/test_stdout_backpressure_pty_reader.al`（确定性 139）：协作写余量/
   stdout 队列的借用窗口——崩溃栈 `DrainOnlyRound → DrainDeferredFrees → Free`
   （>8KB malloc-fallback 缓冲二次释放，UAF 写先破坏堆元数据）。弱持有：余量/队列
   槽未持真实引用，FULL 模式靠 GcMarkRoots 的 mark 保活。
2. `tests/functions/test_extern_shadow_bytecode.al`（套件内复现，单独运行偶发通过）：
   extern shadow 路径同类形态。

归因：缺陷本体（无引用借用窗口）为**既有**；引爆者（环模式正确 RC 释放 +
无 mark 掩蔽）为本次翻正。**处置**：默认回退 mark-sweep；环收集器保持
`AL_GC_CYCLE=1` 可用；翻正前置 = 持有者审计逐项补真实引用（即"所有依赖
MarkSweep 的数据走回 RC 路径"清单），审计完成前生产默认不切换。

修复（已落地）：`SetEmbedTeardown` 门禁 + TLS 批次 teardown 旁路
（驱动 20/20、apy 20/20、fork 看护 0/8）。

## 持有者审计落地(2026-10-23 下午,registry v4)

AL_CRASH_FORENSICS 之外新增 `AL_DEAD_REF=1`(release 构建金丝雀:free 时涂
canary,ref 操作触碰已释放槽即爆)与 `AL_WEAK_PROBE=1`(销毁瞬间扫描全部裸指针
注册表)。ASan 抓到本家族的真根因:

**PruneNewborns 解引用已释放头部**。新生儿注册表条目在首个真实引用释放
birth pin 后悬空;prune 的 `fetch_and(~kBirthPinFlag)` 打在已释放/已复用槽上
——最好情况破坏 freelist canary,最坏情况偷走复用槽新对象的引用计数单元
(`GcUnref` 释放无关对象的引用)= 过早释放引擎,pty/extern_shadow 崩溃的源头。

**修复(registry v4,提交 087ba129)**:注册表改为互斥直插(对象发布前);
条目删除与 pin 释放严格配对 ⇒ 条目存在 ⇔ pin 未释放 ⇒ prune 永不解引用死对象。
首引用即刻摘除(消除 pin 延迟,`test_gc_ex_payload_string_retention` 泄漏门
97MB→48KB 恢复绿);候选缓冲条目加收集器 pin(轮次旗标检查/快照永不触碰已释放
内存);pending 数据释放按旗标去重。

**验证**:pty 4/4、extern_shadow 6/6、ext_retention、apy 全绿;gc/functions/io
套件 `AL_GC_CYCLE=1` 仅剩 2 失败(见下)。嵌入驱动/apy/看护 UT 维持绿。

## 剩余翻正阻塞:预先存在的陈旧单字节写(2026-10-23)

`AL_DEAD_REF` 在 **FULL 模式同样**抓到(`test_gc_string_build` + FULL):
`[SLABSTALE] got=0x5AFEC0CEBAADF00D` —— canary 第 4 字节被清 1 个 bit
(0xDE→0xCE = bit4 = `kPendingPinFlag`),即**对已释放 256B 容器缓冲
(bucket 4)的单字节陈旧写**,来源为双重 `FreeObject` 的旗标清理路径(第二次
Free 的 `[SLABDBL]` 检测被翻转后的 canary 致盲)。cycle 模式分配节奏使它命中
freelist 链(致命),FULL 模式命中活槽(静默)。受害槽证据
(`[+16]/[+24]` 为前代对象的 GcHeader prev/next 残留):
`ptr=0x10a2bcc10 bucket=4 size=216`。**翻正前置 = 定位该越界/悬空写**
(疑似 f-string/字符串拼接路径对已释放 GcStrData 缓冲的借用窗)。canary 层已
就位,复现:`AL_DEAD_REF=1 al tests/gc/test_gc_string_build.al`(FULL 即可复现)。

## 陈旧写深挖(2026-10-23 晚,free-site 环全局化 + 双探针)

新增交叉线程归属(free-site 环全局化,256 项)与两个探针:`SLABDBL2`
(FreeObject 入口金丝雀——第二次 Free 的旗标清理会致盲 SLABDBL 检测)与
`DRAIN-DEAD`(pending 释放排水打在已释放孩子上)。实测两者均**未**触发,
但受害槽形态不变:

- canary 位翻转 = `sweepGrace.fetch_and(~kPendingPinFlag)` 语义
  (0x5AFEC0DE→0x5AFEC0CE,bit4),打在已释放 bucket-4 槽(216B 请求);
- 金丝雀 16B 窗([8..24),SealSharedSlot 涂)的高 qword 完好 → 翻转仅及低
  qword 的字节 12-15 = sweepGrace 的 4 字节;
- free 距离 pop 超过 256 次 free(高 churn;全局环仍报 not in ring);
- 受害槽 [+16]/[+24] 为前代对象 GcHeader prev/next 残留(地址多次复用)。

**工作理论**:pendingDataReleases 条目跨槽生命周期存活(ABA)——前代
pending child 的条目在该地址被复用后由排水 `fetch_and` 命中;两个探针未触发
说明翻转发生时槽内容既非完整 canary 也非可判死对象(时序窗口更细)。下一步:
给 `DeferDataChildRelease`/`DrainPendingDataReleases` 条目加代际戳
(注册表 v4 的同款解法),或在 `slab().Alloc` 侧对 bucket-4 槽加 epoch 标记。
复现:`AL_DEAD_REF=1 al tests/gc/test_gc_string_build.al`(FULL 模式即可)。
