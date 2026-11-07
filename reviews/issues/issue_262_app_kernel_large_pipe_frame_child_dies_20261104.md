#262 — [vm·调用序列·高（已修复）] App 内核上下文 os.spawn 子进程管道大帧（>~450B）应答后死亡：≤~410B 同流程存活；裸 al 父进程同帧存活

## 分类

- 类别：vm 调用序列 × 帧数组扩容（第三方上报，蓝军代立案；原 os spawn 管道假设已被推翻）
- 风险：高（下游编辑器的深路径 quick-open 会话确定性中止；并非当初怀疑的 spawn 管道帧尺寸问题）
- 日期：2026-11-04
- 状态：**closed（2026-11-07，根因定位并修复，alang `75624432`）**

## 根因（2026-11-07 定位，与"管道帧尺寸"假设无关）

VM 调用序列的 caller 栈悬空引用：`CallCode`/`InstDoCall`/直接调用快路径在
`PushFrame` **之前**取 `CurrentStack()` 引用；PushFrame 按需扩容执行器的
frame 数组（`resize(size*2+1)`），扩容时数组搬移、引用悬空。悬空读到的
caller 栈 size 为垃圾（实测 0）→ arg-pop 下溢（索引回绕到缓冲区之前）→
前向写破坏相邻内存 → 尾随 `SlotStack::Resize` 从已释放内存算尺寸 →
`SlotStack::Grow` 的 `operator new(巨量)` 在 malloc 之前抛 `std::bad_alloc`。

**确定性边界 = 协程 shell 预分配**：切片结束时 `hf->stack.resize(32)`（为
下一片预分配 32 个 shell 帧），换入后 frame 数组 size==32——递归第 33 次
push 首次触发扩容。这解释了全部观测：10/10 确定性、deep walk 在 ~33 层
死亡而浅 walk（≤12 层）存活、"帧尺寸阈值"假象（深路径只是让递归更深）、
RSS 82MB（非堆耗尽）、`MallocErrorAbort` 无效（libc++ 对超限尺寸在 malloc
之前直接抛出）。

## 观测行为（实测，报告方转发）

- **触发条件（App 内核上下文，os.spawn 子进程管道写帧）**：帧 >~450 字节 → 子进程收齐全部字节、成功应答、随即死亡；帧 ≤~410 字节 → 同流程存活。
- **证据链**：mock 落地日志 `request=473 got=473 → respond-done → exit`——子进程视角收发完整后异常退出（同 mock 在 ≤410B 帧下常驻服务不退出）。
- **上下文对照**：裸 al 父进程发送同样 473 字节帧 → 子进程存活。父进程上下文（嵌入式内核 vs 裸解释器）是判别变量。
- **二进制窗口**：2026-11-03/04 批次内的调度/调用面改动使递归深度敏感性显形（上午旧二进制不触发）；与 spawn 管道原语（#224/`2316dec3`）无关。

## 修复（alang `75624432`）

- 所有 PushFrame 位点改为「PushFrame 前按值捕获 caller 栈 size，push 后
  重绑 caller 栈引用」（`CallCode`、`InstDoCall`、直接调用快路径、方法调用路径）。
- arg-pop 下溢条件保留为永久不变量 bust（`[CALL-UNDERFLOW]`，具名崩溃）。
- 崩溃取证补强：worker FATAL 打印运行中协程 id + 帧；调度层 `std::bad_alloc`
  专项 catch 打印当前指令（code+pc）；`std::new_handler` 捕获失败分配的
  原生栈（capture-only，语义不变）；concat 不可能长度 bust。

## 回归

`tests/jit/test_deep_recursion_module_call_rebind.al`：协程驱动递归跨越
shell 边界与两次帧数组扩容，循环体内调用导入模块函数。全量套件 1294 项，
仅预存 weak-container RED 守卫失败（与本缺陷无关）。

## 观测证据中被推翻的部分（勘误）

- 2026-11-07 的「受控对照复确认」（深路径 vs 短路径）当时被解读为大帧
  管道缺陷的证据——实际该对照的深路径运行里，quick-open 的
  `searchMaxDepth=12` 扫描深度看不到 160 层深的文件，文件从未打开，
  didOpen 从未发出；「会话死亡」是「文件未打开」的同形假象。
- 「管道帧尺寸阈值」（~450B）从未存在：4.4KB didOpen/hover 在裸内核
  harness 中修复前后均正常；浅路径小帧死亡、深路径大帧死亡都是同一
  VM 缺陷在不同递归深度下的表现。

## 复现（修复前）

下游编辑器（App 内核）+ 深目录工作区 + 深路径文件 quick-open：递归
walk 至 33 层即触发 `[FATAL] scheduler worker thread exception:
std::bad_alloc`。最小 ALang 复现：类方法自递归 + 循环体内导入模块函数
调用，co 内递归过 33 层（回归测试即此形态，stdlib-only）。

## 关联

- #224（spawn 管道原语审计）/ `2316dec3`（writeBytes）/ #257 / #221 / #162（stdout 反压）——这些方向的怀疑均与本缺陷无关（GC/scheduler 竞争假设不成立：缺陷纯确定性、单线程可复现）。
- 报告方原始 filings（原号 #100）并入本单，原文件删除。
