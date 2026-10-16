# 141 — [VM/内存安全] FreeAccess(Windows ASan)SlabAllocator::Refill 共享 freelist 野指针 AV(一次性,写者未定位)

- **分类**: VM 内存安全(slab 堆内陈旧写 → 延迟野解引用;写者未定位)
- **风险**: **高**(下游 GUI 应用一次性崩溃;macOS release 已现第二平台真实现场;护栏已落地,等下一次现场指纹或白盒审计命中)
- **日期**: 2026-10-08
- **状态**: tofix(2026-10-16 red 方处置:#164 已消除白盒审计定位的写者类(代码核验);
  TSan 全量插桩追猎修复四类跨 worker 野写族 `ad1d86bc`;macOS TRAP=1 FA soak
  15/15 零金丝雀覆写。Windows 面金丝雀复验待实机会话。详见 `tofix_issue_141.md`。
  历史状态留档:闭环标准 (b) 达成:金丝雀真实现场指纹已捕获;修复树复跑仍现
  **字节错位指针**新指纹——独立写者实锤,见文末现场三;复现驱动
  `agent/fa_refill_av/fa_premature_free_scene.al`。2026-10-13:野指针 Free 守卫
  (`834638fb`)蓝军验收通过——后续 "Free 毒值指针" 直接产出写者帧,捕获就绪;
  验收记录见文末)

## 现象(实测,下游 FreeAccess 移交,Windows ASan 构建)

点击 A 区域(父目录窗格,此前有鼠标事件洪流)后进程崩溃:

```
SUMMARY: AddressSanitizer: access-violation <checkout>\lang\c\vm\gc.h:347 in
         lang::vm::SlabAllocator::Refill(int, struct lang::vm::SlabAllocator::FreeNode **)
Thread T13 created by T0 here:
  ... std::vector<std::thread>::emplace_back ...
  #9  lang::vm::VM::MnStartWorkers(void) vm.cc:7930
  #10 lang::vm::VM::Run(...) vm.cc:7538
  #11 main main.cc:908
```

- 行号逐位核对:崩溃二进制与 HEAD(`21280d04` 时代,含 #135 有界 refill)完全一致——`gc.h:347` 即 `for (... i < kRefillBatch && cut->next != nullptr; ...)` 共享 freelist 行走循环,`vm.cc:7538/7930` 对应当前树的 `MnStartWorkers` 调用/线程创建点。
- 崩溃语义:`gc.h:336` 处 `chain = b.freelist->next` 读取成功且非空,`347` 行走 `cut->next` 时 AV——**共享 freelist 第 2 个节点的 `next` 指针是野值**。T13 为 M:N worker(分配线程),非清扫线程。
- ASan 报 `access-violation` 而非 `heap-buffer-overflow`:slab 页为整块 `malloc`/`mmap`(gc.h `AllocPage`),**页内槽位之间无隔离区**,堆内腐蚀对 ASan 不可见,只有链走查踩到野指针才显形——崩溃点与腐蚀点严重解耦。
- 用户报告仅出现一次;多轮人工点击复跑(默认环境 + `AL_CO_MN=0` 对照)均未复现。

## 定位过程(2026-10-08,macOS/win-host 双平台)

1. **分配器守恒性排除**:全工作负载(mem_suite 全源、事件总线 churn、exception/intrinsic churn;release/ASan × `AL_GC_THRESHOLD∈{1,64,5000,默认}` × M:N/单 worker × macOS/win-host)下 `AL_SLAB_VERIFY=1`(外部/错桶 Free)与 `=2`(共享 freelist 整链走查)全程零命中;`AL_SLAB_DEPTH` 采样证实槽位守恒(页数×槽 ≈ f + cache + live,例:b128 页 15×511=7665,f=7478,c≈180,live≈2)。分配器自身无槽位丢失、无错桶、无链腐蚀。
2. **落点漂移定性(为何现在才崩)**:#135 有界 refill 使共享 freelist 从"≈0 常驻"(整段即被 splice 进线程 cache)变为**长期驻留数千槽**(实测 f=7527)。对已释放槽位的陈旧写(过早释放类缺陷的必然产物)过去落在几微秒内即被复用的 cache 槽上(腐蚀对象,隐性或异形崩溃);现在高概率落在长寿的共享 freelist 节点 → 延迟的 Refill 野解引用。**#135 不是缺陷引入者,是显形放大器**。
3. **与 #137 的关系**:#137(VM 布局敏感野写)已于上游以 macOS TSan 布局重建实验关闭——`12fa2734` quorum fence 终态上复现失败。但 **FA 崩溃树包含 `12fa2734`**,故本单写者要么是 fence 覆盖面之外的残余路径,要么是独立野写者。#137 关单实验未覆盖 Windows 布局 + FA 工作负载。
4. **本地复现未命中**:按 FA 形态构造的 VM 级 soak(事件总线:生产者协程洪流 + 主帧有界 channelSelect 派发 + fs.listDir/Dict/字符串重建 + 闭包 upvalue churn + 拷贝协程;放大至 3760 事件/轮 × 数十轮)release/ASan 全绿;事件循环、select 窗口、pump 形态均覆盖。

## 影响与根因方向

- 影响:生产 TUI 长跑应用一次性崩溃;频率极低但后果为进程终止。
- 根因方向(嫌疑排序):某条路径持有已释放对象的 Slot/GcHeader 指针并跨 GC 边界写入(过早释放类);野写者写小枚举/指针值到空闲槽(与 #137 同族,布局漂移受害区);slab 内部缓冲越界(增长路径已审计配对,嫌疑低)。
- 白盒审计目标:`E().frame_->type = CodeModule/Function/Class` 九个写点(vm.cc:5594/5652/7479/14839/16566/18861/19382/19589/20316)的 frame_ 来源;`poolExecs_` 复用/teardown 与 sysmon、事件循环引用的交接窗口;upvalue close 路径 `*stackPtr` 写的指针失效点(vm.cc:202-205/6824-6825)。

## 已落地的检测护栏(下次出现即当场捕获)

| 护栏 | 提交 | 捕获面 |
|---|---|---|
| `AL_SLAB_VERIFY=2` 共享 freelist 每轮整链走查(节点须在本桶页内 + 链长有界,`[SLABCHAIN]` 引爆) | `a2c9aaa9`/`38dd6db7` | 链节点腐蚀(FA 崩溃的同点位,提前到 GC 轮边界) |
| `AL_SLAB_POISON` 金丝雀(默认开启):共享 freelist 槽位 `[8..64)` 涂 `0x5AFEC0DEBAADF00D`,refill 出槽校验,`[SLABCANARY]` 打印 7 个 qword 存活字节 | `3c5317f2` | 一切落在驻留槽位 `[8..64)` 的陈旧写,残留值直接刻画写者形态(NaN-box Slot 标签 / `CodeType` 枚举 / 原始指针) |
| `AL_SLAB_DEPTH`(`[GCPAGES]` 追加 f=/c=) | `a2c9aaa9` | 驻留形态判定(f/c/页数三角) |

## 复现与验收

- 下游人工点击路径不可控(一次性问题);等价验证 = FreeAccess pty 自动化 soak,驱动已入库
  `agent/fa_refill_av/fa_pty_soak.al`(输入型 pty,子进程输出重定向文件消除背压死锁;SGR 鼠标
  hover 洪流 + 点击导航 + 滚轮;金丝雀/走查默认在线)。运行矩阵:

```bash
# macOS / Linux(FA 与 atui 为仓库同级 checkout 时):
AL_VM_WATCHDOG=off TERM=xterm-256color AL_SLAB_VERIFY=2 \
  output/bin/al agent/fa_refill_av/fa_pty_soak.al
# 放大:AL_CO_SCHED_STRESS=on / AL_GC_THRESHOLD=1;ASan 构建会话显著变慢,
# 用 AL_SOAK_ROUNDS 调量;AL_SOAK_FA_DIR / AL_SOAK_LIB_DIR / AL_SOAK_AL 重定位。
```

- macOS 已完成:release 5+ 会话(1000+ 轮)+ ASan 双会话(含 stress 28 分钟/36MB 渲染吞吐)
  全部零 bust;win-host 见下。
- win-host(Windows 11)已完成(2026-10-08,release 构建):驱动补齐 Windows 分支——cmd /c
  启动;捕获文件以隐藏临时名落在 checkout 内(受 .gitignore 隐藏文件规则覆盖);FA 的
  main.al 未设 AL_MODULE_PATH 时按自身 checkout 根自举,驱动无需注入。两个会话 PASS:
  release 与 `AL_CO_SCHED_STRESS=on` 各 15/15 轮,金丝雀/整链走查零命中,进程干净退出
  (exit 0)。
- 顺带修正探测缺陷(两轮 win-host 预跑误报 wedge):原探测以"捕获文件停止增长"判输入停摆,
  而边界选择位的导航键 diff 出零字节重绘即触发误报;shutdown 的 q 键随后被正常应答
  (捕获尾部完整退屏序列 + exit 0),证明输入管线存活。现改为 Down+Up 反向导航键,仍冻结
  时以 q 键应答(进程退出)做活性裁决——活性必须断言对输入的响应,而非输出增长。
- 无关观察(非腐蚀信号):每轮会话捕获头部一条 stderr
  `<atui-checkout>\atui\terminal\backend.al:63:15: CancelledError: unhandled exception in
  coroutine: coroutine cancelled`——teardown 取消输入协程时取消异常逸出到 VM 的协程故障
  打印(stderr 无缓冲先落盘,故显于文件头);进程仍 exit 0,属外观噪声,不构成 bust。
## 2026-10-08 现场补充:macOS release 首例(守卫静默 → 定位到 thread cache 驻留面)

下游 FreeAccess macOS 会话崩溃(默认环境,无 AL_* 定制;二进制为当日 17:29 构建的
HEAD `86d2c21d` 时代,含 #124 修复与全部 #141 护栏):

```
[ABORT] why: SIGSEGV
3   al  _ZN4lang2vm5GcNewINS0_6ObjectEJEEEPT_DpOT0_ + 52
4   al  _ZZN4lang2vm2VM22IntrinsicChannelSelectERKNS1_12SlotArgsViewEENK3$_0clExRKNS0_4SlotE + 64
5   al  _ZN4lang2vm2VM22IntrinsicChannelSelectERKNS1_12SlotArgsViewE + 2420
6   al  _ZN4lang2vm2VM14InstCallIntrinEl + 17164
7   al  _ZN4lang2vm2VM12RunCoroSliceEPNS0_9HeapFrameEi + 18320
8   al  _ZN4lang2vm2VM12MnWorkerLoopEv + 1868
```

- 崩溃点:`GcNew<Object>+52` = `SlabAllocator::Alloc` 的 **线程 cache 弹出路径**
  (`cache[idx] = node->next`,gc.h)——不是 #141 Windows 现场的 Refill 共享链行走点,
  而是同一野写族的另一显形面。
- 形态:FA 退出窗口。stderr 时序:先有 teardown 取消输入协程的
  `backend.al:63:15: CancelledError` 噪声行,后崩;事件环显示双 channelSelect 5ms
  轮询器全程活跃(最后 48 条事件为两组交替 select-state ctx 的 Pop/DelTimer),
  崩溃协程正是被 poll timer 唤醒、`deletePollTimer`(ev 环 tag=2 无-op 取消)后进入
  `returnPair` 分配结果 pair 时在 `GcNew` 处 SIGSEGV。
- **守卫静默的关键推论**:该二进制含共享链每轮行走(默认开)与金丝雀,均未引爆。
  共享链行走只覆盖 `b.freelist`,金丝雀只涂共享链进入槽 `[8..64)`;**线程 cache
  驻留槽对两者均不可见**。野写落在 cache 驻留槽(或落在最后一次 Collect 之后)即可
  无声存活到 cache-pop 野解引用。写者嫌疑面收窄为:**线程 cache 驻留槽上的陈旧写**
  (过早释放类,写者仍为悬垂引用的持有者)。
- 取证行解码勘误(防再误读):`[CRASH] dispatching timer: ctx=0x0 cb=0x0 id=N` 中
  ctx/cb 在回调返回后清零、id 永不清零——该形态表示"最近一次派发已完成",并非
  空回调派发;只有 `in-flight` 形态才指向正在执行的回调。

### 白盒审计补充(同日)

- **取消注入点 teardown 覆盖完整**(vm.cc 协程切片起点):ChannelSelectTeardown /
  WgWaitTeardown / WaitAnyParkTeardown / ConsumeAbandonedNativePark /
  MutexDetachParked / WgDetachParked / EraseStdinBlockedCoro / StdoutTeardown /
  DetachResultWait 全部在位;readRaw 泊车在 stdinMutex_ 内锁内登记 +
  WAITING 先行标记,取消路径 EraseStdinBlockedCoro 对称。未发现 select/stdin
  泊车状态在取消路径的悬垂遗留。
- **关停顺序**:MnShutdownWorkers join 全部 worker 后才 ReleaseAll/`~VM`,
  worker 不可能在堆整体释放后仍执行切片——崩溃不在 C++ 关停 UAF 窗口内,
  属 ALang 执行期(应用层退出循环仍在跑 VM)的稳态腐蚀显形。
- **select×cancel 值吞噬语义**(最小复现钉定,非腐蚀):被取消的 select 泊车协程
  若已消费缓冲值,值随协程死亡丢失(at-most-once under cancel);测试按
  单调 FIFO + 下界断言处理,不按精确总量。
- **post-#124 pin 配平**:`performRecv`/rendezvous 取值的 pin 随槽位移动契约由
  `test_co_channel_rendezvous_object` / `test_co_channel_select_object_handoff`
  看护,本轮全绿;未发现新失衡。

### 已落地的取证增强(下次现场即全指纹捕获)

- 崩溃报告落盘:`<TMPDIR>/alang_crash/al_crash_<UTC时刻>_<pid>.log`
  (`AL_CRASH_DUMP_DIR` 覆盖;启动时保留最新 20 份),stderr 与文件双写;
  Windows 维持时间戳 `.dmp`。`AL_CRASH_DUMP_SELFTEST=1` 非致命自检。
- `si_addr` + 故障 pc + 故障地址周边 17 个 qword 安全读转储(写入者指纹原位捕获)。
- `[CRASH] slab op:`(故障线程最近 slab 操作 + bucket + node + 各桶 cache 长度/链头)、
  `[CRASH] vm frame:`(故障协程 id/函数/pc)、`[CRASH] gc rounds:`(最近 32 轮)、
  `[CRASH] slab busts:`(完整性护栏命中史)、timer 行 in-flight/completed 显式区分。
- **共享链行走 + safepoint 到达线程自走 cache 链**(`[SLABCACHE]`,默认开):
  补上本次暴露的 cache 驻留面盲区——下一个现场将在 GC 轮边界引爆并给出指纹,
  或在 cache-pop 故障原位给出内存指纹。
- 看护:`tests/gc/test_gc_crash_dump_selftest.al`(自检全链)、
  `tests/gc/test_gc_slab_cache_walk_select_cancel.al`(双 5ms 轮询 + 取消循环 +
  AL_GC_THRESHOLD=1/stress 下最大 cache-walk 覆盖,gc,coroutine 三轮全绿)。

- 闭环标准:(a) 白盒审计定位写者并修复,soak + 全门禁验证;或 (b) 金丝雀在真实/soak 现场捕获指纹后按指纹修复。

## 2026-10-09 现场二:写者指纹首次捕获(cache-pop 野指针原位取证)

同一野写族在取证版二进制上复现(下游 FA macOS 会话,默认环境;stderr 全文与
`<TMPDIR>/.../alang_crash/al_crash_20261009_005741_25805.log` 落盘,未入库):

```
[CRASH] fault addr: 0x0100000009cb6deb
[CRASH] slab op: cache-pop bucket=4 node=0x0100000009cb6deb reqSize=200
[CRASH] mem around fault: 17/17 <unmapped>
[CRASH] vm frame: coro=1 fn=App::RunOnce (code type=1 idx=197 pc=132) src=.../atui/app/app.al
```

- 崩溃机制:主线程 bucket-4(256B)cache 弹出时,链头已是野值
  `0x0100000009cb6deb`——即**上一个 pop 从某个 cache 驻留槽 B 的 offset 0(链域
  qword)读出的值**。B 已作为内存交给 GcNew,野值在下一 pop 显形。崩溃点
  `App::RunOnce` pc=132(InstNewObject→RunClassInit→GcNew<Object> 200B)只是
  无辜的下一个分配者。
- **写者指纹(写入 B+0 的 8 字节)**:`EB 6D CB 09 00 00 00 01`。
  - 非 NaN-boxed Slot(Slot 标签占 top-16,均为 `0xFFFx`;该值 top-16=`0x0100`);
  - 非有效指针(bit 56 置位,越出用户态 VA,故周边 17 qword 全部 `<unmapped>`);
  - 非小枚举/标志;形态一致于**原始缓冲区内容**(二进制数据)被经悬垂指针写入——
    低 28 位恰与合法 bucket-4 槽指针 `0x9CB6DEB08 >> 8` 吻合、byte7=0x01:或为巧合,
    或为 1 字节错位的指针写;结合 FA 的文件/预览/diff/图像缓冲负载,"悬垂缓冲
    指针 + 内容字节写"假设优先。
- **时间窗**:主线程,上次干净 safepoint cache 行走(seq=352,`slab busts: none`)
  后 **86ms** 内;正值churn 突发(4 秒内 32 轮 GC,单轮 freed 最高 47.7k,
  pages 244→265,双 5ms select 轮询器全程活跃)。
- **写者嫌疑面收窄**:持有 bucket-4 级内部缓冲(flatAttrs/elements/哈希桶数组/
  字符串与 bytes 堆数据)悬垂指针的路径,跨 GC 边界写入内容字节——原生模块
  (atui_image/atui_diff/atui_text 的解码缓冲)与 fs 读路径持裸数据指针跨轮,
  为首要审计对象。
- **新增护栏(随本次分析落地)**:cache-pop 时对链头与新链头做 pop-time 链域
  合法性检查(8 对齐 + bucket 页址跨度,快路径两次比较),失败先在 pageMutex_
  下对真实页表复核(并发 carve 的边界滞后不致误报),确认后**受控引爆**
  (`[SLABPOP]`):被投毒槽本身可寻址,直接转储其 64 字节 = 写者指纹原位全捕获,
  替代对野指针的盲目解引用。看护:`[SLABPOP]` 路径由 gc,coroutine 全绿回归覆盖。
- 下一次现场预期:pop-time 检查在投毒后第一次分配即引爆,`[SLABPOP]` 给出
  被投毒槽的全部幸存字节(写者写入的完整内容,而非单个 qword)。

### 2026-10-09 深挖:channelSelect 交接窗口加固(写者嫌疑面第一嫌疑修复)

结构解码与暴露窗口分析(GcHeader 32B:refcount/type/marked/prev/next;Object 200B:
header+className(std::string)+attrs+classCodeIndex+九个载荷指针+flatAttrs;List 88B):

- `InstCallIntrin` 分发**无 GcGuard**;`channelSelect` 的 `returnPair` 中,
  `value` 从 channel 缓冲/会合表项弹出后到落入 pair->elements 之间横跨**两次
  GcNew 窗口**,期间仅引用计数保护——而 SweepPhase 对非 string 对象**无视
  引用计数**释放未标记对象。配额机制(MnEnterSafepoint 时序)理论上使主线程
  窗口闭合,但 #136 后配额记账的残余风险无法纯静态排除,且 #147 家族的
  单 worker 内联路径同样受益于闭合该窗口。
- 修复:returnPair 全程 TempRoot 守护——新增 `SlotTempRoot`(按 SlotType 提取
  堆头,object/string/bytes/callable/coro/exception/int64-box 全覆盖),value 与
  pairObj 双守护,对齐 list 内建既有模式(vm.cc:11831 注释所述契约)。
- 若写者即此窗口,本修复直接闭环;若另有写者,mprotect 页陷阱(见取证增强)
  将在下次现场给出其原生栈。
- 同批修复 pop-guard 慢路径宽松缺陷:复核补 8 对齐(本次现场错位野值
  `0xad2b2990a` 曾溜过仅查页归属的复核,晚一拍引爆)。

### 取证补全(与加固配套,一次性配齐)

- **mprotect 页陷阱 `AL_SLAB_TRAP=1`**(默认关):释放槽隔离不复用,整页全空
  即 mprotect(PROT_READ)——悬垂写穿透即**在写者现场** SIGSEGV,abort 取证
  直接给出写者原生栈 + vm frame。被陷阱页在下一 GC 轮回流通,驻留内存上界 =
  单轮释放量(实测 trap 开启多驻留 7/51 页,有界)。这是把"指纹"变"人赃并获"
  的决定性手段;写者若落在部分存活页仍有盲区,由 pop-guard + 金丝雀补位。
- `[SLABPOP]` 升级:转储投毒槽**完整 256B** + 前后邻槽各 64B(此前仅 ±64B
  中心窗,写者可能写得更宽);新增线程 slab 操作历史环(最近 16 次)进
  crash 报告;新增受保护页计数行。
- 文件名两修:`al_crash_<YYYYMMDD>T<HHMMSS>Z_<pid>.log`(时刻字段加 T..Z
  明示,治 `062109` 误读);TMPDIR 尾斜杠剥离(治 `T//alang_crash`)。
- 看护:`test_gc_slab_trap_churn.al`(trap 开启下重度 churn + 双轮,无误报)、
  selftest 断言同步更新。




## 白盒审计记录（2026-10-08，会话内静态走查）

九个 `E().frame_->type` 写点全部通过 `E().frame_ = &frameStack_[frameDepth_-1]` 再入址，
frameStack_ 是 exec 自有的 `std::vector<Frame>`，push_back 扩容会使**先前取用的 Frame* 悬垂**；
逐一核对写点均无跨调用持有（写前重取址），未发现现存悬垂写。

**发现一个真实写者类（未修复，需定语义）**：

```
VM::FindLoadedName (vm.cc:6844)
  └─ moduleObject->attrs.Find(internId)            # FlatHashMap，返回桶内 Slot*
       └─ InstDefineFunction 捕获路径 (vm.cc:14653)
            └─ FindOrCreateOpenUpvalue(foundSlot)   # 开放 upvalue 的 stackPtr 指向 attrs 桶存储
                 └─ VM::InstStoreUpvalue (vm.cc:20653)
                      target = slot;                # *stackPtr 写 → Rehash 后即野写
```

- `Object::attrs` 是 `FlatHashMap`（open addressing，`flat_hash_map.h:196 Rehash`
  把 entries 全量搬迁到新 buckets_）——`Find` 返回的 `Slot*` 在**任何触发扩容的
  Insert 之后悬垂**。
- 开放 upvalue 经 `InstStoreUpvalue` 的 `*uv->stackPtr` 写值、经关闭路径
  （`vm.cc:203/6825`）读值；写 NaN-box Slot（tag 字节 = 小枚举值）落入已释放
  桶内存——**与 #137 观测的野写字节签名（0x52/0x56 类小枚举）同族**，落点若在
  slab 页内的已释放槽（slab 桶从同一堆分配）即为延迟 Refill 野解引用。
- 触发条件：闭包捕获的名字**只存在于模块 attrs**（symbolIndexFlat miss 的动态
  属性，如跨模块 `mod.x = ...` / M:N 下 worker 经 SyncModuleRootFromAttrs 的
  attrs 写路径）且捕获后该模块 attrs 再次 Insert 触发 Rehash。M:N 运行时模块
  attrs 写入是常态（worker 存量落在 attrs），窗口真实存在。
- 为何 ASan 未报 UAF：野写点在已释放的 malloc 桶内存上——ASan 应报
  heap-use-after-free；FA 现场只报了 access-violation（崩在 slab freelist 行走），
  与「写者写入已释放桶 → 腐蚀同堆 slab 页内 freelist 节点 → 延迟解引用」链一致，
  但未获直接证据。金丝雀（slab 槽 [8..64) 涂写）不覆盖 malloc 桶内存，此形态
  现场不会被 [SLABCANARY] 捕获——依赖 ASan 在写点当场命中。
- 修复方向（需定语义后再动）：(a) attrs 源捕获改为立即闭合（按值捕获，失去
  别名语义——动态属性本就绕过 vars 通道，影响面待评估）；(b) 为模块动态属性
  引入稳定 cell 间接层；(c) FindLoadedName attrs 路径禁止返回给开放 upvalue，
  改为「先回填 module frame vars 再按 vars 捕获」（vars 定长稳定）。倾向 (c)。

## 2026-10-09 写者定案：确定性复现 + ASan 原位捕获（见 #164）

本单追踪的写者类已由蓝军做成**确定性复现**并实锤（新单 `issue_164` 承载全部
证据，#141 状态推进为「写者已定位」）：

- 复现形态：函数内定义类 + 类属性闭包捕获外层局部（freeVarNames）+ 定义函数
  返回后实例化 + 名字恰为模块动态属性（`mod.x = ...`/`setattr`）→ 捕获落
  attrs 桶内 `Slot*`；之后任意足量 attrs 插入触发 `Rehash` 释放旧桶数组 →
  `InstLoadUpvalue`（vm.cc:20843）悬垂读 / `InstStoreUpvalue`（vm.cc:20856）
  **悬垂写、写值受控**。ASan 双向 heap-use-after-free 报告，free 栈直指
  `FlatHashMap::Rehash → SlabAlloc::deallocate → SlabAllocator::Free`。
- 桶数组 ≤8192B 回 slab 池（本单两次下游现场的 freelist/cache-pop 崩溃签名
  同域）；>8192B 回 malloc（ASan 取证形态）。守卫
  `tests/gc/test_gc_upvalue_module_attrs_dangle.al`（RED）。
- 本单既有护栏（金丝雀/整链走查/SLABPOP/mprotect 陷阱）对写者依然有效且互补：
  复现驱动可作 soak 语料放大验证修复后的腐蚀归零。
- 闭环路径更新：修复 #164（attrs 源捕获关闭或 cell 化）后，本单以
  `agent/fa_refill_av/fa_pty_soak.al` + `AL_SLAB_TRAP=1` 复跑下游形态验证。

## 2026-10-10 闭环推进：写者已修复（capture-cell），soak 复跑通过

- **写者修复**：#164 已按「非帧源捕获立即 cell 化」修复（attrs 桶指针
  不再进入任何开放 upvalue；同帧兄弟闭包共享 cell、跨实例各自快照），
  #163 的方法分派绑定使方法调用面同样安全。写者类
  （`InstStoreUpvalue` 悬垂写、写值受控）整体消除——本单追踪的
  「slab 堆内陈旧写」首要写者不复存在。守卫
  `tests/gc/test_gc_upvalue_module_attrs_dangle.al` release + ASan 双绿。
- **soak 复跑（默认护栏组：金丝雀/整链走查/SLABPOP）**：修复树上
  `fa_pty_soak.al` 15/15 轮 PASS，FA 干净退出（exit 0），零
  SLABCANARY/SLABCHAIN/SLABPOP 命中。macOS 侧累计 release 会话
  （1000+ 轮）继续零 bust。
- **TRAP 路径受阻（新单 #168）**：`AL_SLAB_TRAP=1` 下的 FA boot 崩溃与
  trap-churn 秒崩均定性为**陷阱页节点未剔除线程 cache**的取证工具自身
  缺陷（基线二进制同崩，非写者复活）——TRAP soak 验证待 #168 修复后
  补跑。本单闭环标准 (a) 的「白盒审计定位写者并修复」已达成；最终关单
  以 #168 修复后的 TRAP soak 复跑 + 下游 FreeAccess 实机观察为准。

## 2026-10-10 现场三：下游高频场景驱动 + 修复树复现——独立写者实锤（字节错位指针指纹）

下游 FreeAccess 会话提交场景驱动 `agent/fa_refill_av/fa_premature_free_scene.al`
（驱动 FA e2e smoke 工作负载 N 轮，崩溃信号/转储检测，路径全部 env-var 化；
TRAP 不启用——见 #168，trap 会把本场景转化为 boot SIGBUS 掩盖 free 位点指纹）。
工作负载为 FA 编辑器选区/状态栏版本（freeaccess 631fca5）的
导航/rescan/编辑器输入/弹窗 + ATUI native 模块渲染。

### 矩阵一：修复前二进制（09:05 构建，早于 84ae3685 的 #164 修复）

4 轮 smoke（AL_SLAB_VERIFY=2 + 默认金丝雀/pop-guard）：2 轮子进程 SIGSEGV、
1 轮无崩溃但 smoke 断言成批失败（导航/reveal 类,疑似隐性腐蚀轮,不作断言依据）、
1 轮全绿。其中一轮金丝雀首次在真实现场引爆——**闭环标准 (b) 的指纹捕获**：

```
[CRASH] slab ops (尾段):
 op=refill-shared bucket=1 node=0x0000000a817e8410 reqSize=0
 op=free-push     bucket=0 node=0x5afec0debaadf00d reqSize=0   <-- 毒值被当作对象地址传入 Free
[CRASH] slab busts: bust=foreign-free bucket=0 node=0x5afec0debaadf00d
[CRASH] vm frame: coro=1 fn=ScanDir (fsops.al pc=23)   <- 无辜的下一跳
[CRASH] gc rounds: seq=182..213（churn 突发：单轮 freed 最高 54.5k，sharedNodes ~259k，pages 542）
```

悬垂持有者解引用了已释放且驻留共享 freelist 金丝雀窗口 [8..64) 的槽位，把其
首 qword（FreeNode.next 域，已被涂写）读出当作指针传给 Free——**过早释放家族
的直接实锤**（读侧消费过早释放对象）。该二进制早于 #164 修复,写者与 #164
（upvalue/attrs 悬垂写）同族不同位,当时无法区分。

### 矩阵二：修复树复跑（重建二进制,含 84ae3685 capture-cell 修复）——仍腐蚀,独立写者确认

3 轮 smoke：**1 轮崩溃转储** + 3 轮 smoke 断言成批失败（无崩溃）。崩溃指纹
质变——pop-time 链域守卫受控引爆,捕获到**字节错位的真实指针**：

```
[CRASH] slab busts: bust=cache bucket=4 node=0x00000b3406e81000
[CRASH] slab ops (尾段):
 op=free-push bucket=4 node=0x0000000b3406e8100 reqSize=200   <- 同一地址(0xb3406e810)3 条 op 前刚被 Free 的 200B Object
[CRASH] vm frame: coro=6 fn=_Formatter::_renderTokens (stdlib/logging.al pc=87)   <- 无辜消费者(FA 每次 SyncAll 4 条 debug 日志)
[CRASH] gc rounds: seq=165..196（freed ~6.2k/轮,sharedNodes ~260k,pages 566）
```

被弹出的 cache 节点链域值为真实堆指针 `0x0000000b3406e810` **左移 8 位**
（`0x00000b3406e81000`）——某写路径把真实指针以 1 字节错位写进了已释放/
cache 驻留槽的偏移 0。非 NaN-box Slot（top-16 非 0xFFFx）、非 #164 的受控
小枚举写、非毒值——**字节粒度 off-by-one 的指针写**,指向 VM 内部缓冲拷贝
（flatAttrs/elements/哈希桶数组/字符串堆数据）或原生模块裸缓冲的错位写。
写者面收窄：定位「以字节为单位、源或目的偏移差 1 的指针数组/缓冲拷贝」。

### 结论与工具

- 修复树仍复现 → #164 之外的**独立过早释放/错位写路径**确认,本单保持 open。
- 驱动即「下游 FreeAccess 实机观察」的常驻工具：修复波后以
  `output/bin/al agent/fa_refill_av/fa_premature_free_scene.al` 复跑,
  静默（零崩溃零转储）即场景闭环。
- 附件处置：两份原始 crash dump（035227Z 修复前金丝雀指纹 / 042803Z 修复树字节错位
  指纹）按取证规则蒸馏入上文矩阵后删除，不再随单入库——决定性行已全部在上引
  （free-push 毒值 / cache bust `<<8` 错位指针 / vm frame / gc rounds）。
- 复现命令（FA 与 atui 为同级 checkout）：

```bash
output/bin/al agent/fa_refill_av/fa_premature_free_scene.al
# 可调：AL_SCENE_ROUNDS（默认 4）、AL_SOAK_FA_DIR / AL_SOAK_LIB_DIR / AL_SOAK_AL
```

### 2026-10-10 陷阱期现场波分类(20 份 dump)与指纹交叉印证

`al_crash` 目录 20 份 dump 逐个分诊(本会话取证二进制,含 #164 修复波):

- **[SLABPOP] `033258Z`(真捕获,与 #164 后独立写者同型)**:被投毒槽
  `0x8ad1b0910` 全 256B 转储 = **死去的 list-Object 遗体**——`+0x20` "list"
  (libc++ SSO,size 字节 `0x04` 精确落位 `+0x37`)、死亡时 all-objects 链
  prev/next(+0x10/+0x18)。链域被写入的野值 `0x08adc8d311`(奇数,pop-time
  对齐检查当场引爆)指向**另一个陷阱隔离槽 +1 字节**——写者向 cache 驻留
  节点链域写入"指向已释放对象内部的裸指针",与 #164 后捕获的独立写者
  (byte-shifted 真实指针 `<<8` 写入 bucket-4 节点链域)**同类不同值**:
  写者类 = 向已释放/隔离内存的链域写内部偏移指针。
- **SIGBUS 波**(`033146Z`/`032136Z`/`032244Z` + 02:17Z 爆发)= **#168** 的
  工具缺陷显形(陷阱页节点仍被 cache-pop 分发,无辜分配者写只读页),
  已由 `4229ba83` 存在性核验修复;本会话对 `033146Z` 的离线符号化证实
  故障写为无辜的 `vector<Slot>` 扩容慢路径(独立写者理论不因此动摇)。
- **SIGABRT ×7**(`033153/155/156`、`034135/137/139`、`034314Z`)= SysMon
  看门狗挂起检查(`DumpAndAbort`),发生于并行会话的测试运行——非 #141。
- **`030958Z`** = 64 帧递归爆栈(故障地址在线程栈区)——非 #141。
- **截断 dump ×5**(02:16-02:17Z,0B/40B)= 次要线程二次故障截断主 dump
  (SA_RESETHAND 默认动作)——已由 `39cca8b4` 单写者门 + 信号屏蔽修复。
- **selftest `030947Z`** = 正常自检,非崩溃。

交叉结论:#164 修复闭环了一个写者(Free 读金丝雀毒值作指针的重复释放);
残余写者与 [SLABPOP] 指纹同型——向 cache 驻留节点链域写内部偏移指针
(+1/+2/<<8 三种偏移形态,均指向已释放/隔离对象内部)。场景驱动
(`fa_premature_free_scene.al`)在 FA e2e smoke 高频复现,作为闭环主路径。

## 2026-10-10 现场补充：FA pty smoke 一次性 SIGSEGV + 输出流字节损坏（macOS release，守卫静默）

下游 FreeAccess e2e smoke（默认环境、当日部署版二进制，i18n keyspec 迁移工作树）四轮
运行中三回合异常，形态两类：

1. **一次性 SIGSEGV**（套件中段编辑器预览场景，非退出窗口）：

```
[CRASH] created: 2026-10-10T07:38:28Z (epoch 1791617908, steady 197104885 ms)
[CRASH] pid: 36468  thread: 0x1f064a180
[CRASH] dump file: <TMPDIR>/alang_crash/al_crash_20261010T073828Z_36468.log
[ABORT] why: SIGSEGV
```

（dump 落在下游会话禁止访问的系统临时目录，未能回读；轮次内此前场景全部通过，
非启动路径。）

2. **输出流字节损坏**（两轮，无崩溃）：应用自身渲染流的 UTF-8 序列被改写，pty 对端
harness 的 UTF-8 装配器报非法码点（>0x10FFFF）并打印上下文十六进制。两轮指纹：

```
invalid cp 1131483 at offset 5: 29 77 5e c1 01 fc 94 cf 1b 5b 3f 31 30 30 33
invalid cp 2050180 at offset 4: 6f 05 a5 04 ff 74 22 44 60 fb 01 1b 5b 31
```

坏前导 `0xc1`/`0xfb` 后随非续字节（含紧随的 `\x1b[?1003h` 等正常序列），损坏落在
文本/帧缓冲字节而非 GC 结构本身——与「对已释放槽位的陈旧写落在编码器行缓冲/字符串
数据上」的隐性显形一致（同 ticket 已载的 corrupt 隐性/异形崩溃语义）。损坏轮的模型
错位级联出 23-52 条场景断言失败，掩盖真实时序结果。

环境注记：同机存在第三方失控进程（单核 100% 已运行数日）+ 事件循环空转单
（`issue_170`，鼠标事件后 RunEventLoop 100% CPU）——负载放大时序敏感度，但字节
损坏与 SIGSEGV 无法由负载解释，仍指向野写。基线（无当次下游改动的相邻提交）历史
上亦出现纯时序型 flake，但从未出现 invalid-cp 字节损坏；含新增 CJK 常量表的三轮
中两轮现损坏/崩溃。若需复跑取证：FA smoke 套件即驱动（`tests/e2e/smoke.al`），
建议在其上叠加 `AL_SLAB_VERIFY=2` 与金丝雀（默认在线）等待当场引爆。

### 2026-10-10 中段 SIGSEGV 完整解码(073828Z)+ 双探测器落地 + 13 轮场景覆盖结论

并行会话记录的 073828Z SIGSEGV(当时 dump 在系统临时目录未能回读)本会话已完整
回读解码:

- **写者调用栈**(离线符号化,主线程 coro=1 = FA `ScanDir`/fsops.al):
  `SlabAllocator::Free(0x5AFEC0DEBAADF00D, size=0) ← SlabAlloc<Slot>::deallocate
  ← std::__rotate ← InstCallIntrin(+83892,sorted 内建)← RunCoroSlice`。
  op 环最后一条即 `free-push node=0x5AFEC0DEBAADF00D reqSize=0`。
- **几何定位**:毒值指针 + size=0 精确匹配 `List::intElements`
  (`std::vector<int64_t, SlabAlloc<int64_t>>`,8B 元素)析构在**已释放+涂毒槽**
  上二次运行——begin@+56 落在金丝雀窗 [8..64)、cap@+72 为零 →
  `deallocate(canary, 0)`。即该 List 对象发生**双重释放/晚析构**
  (净引用计数下漏类,#164 修复通道之外的残余路径)。
- **双探测器落地**(默认开,commit 3181bc23):`[SLABDBL]`(size≥16 的二次释放,
  free 现场人赃并获)+ `[SLABSTALE]`(cache 驻留槽在释放与分配之间被陈旧写,
  pop 时幸存 qword = 写者指纹)——关闭文档在案的 thread-cache 盲区。
  现场验证并修正 sub-16 误报(8B intElements 缓冲不拥有 [8..16),其槽位
  padding 属于槽本身可画)。
- **13 轮场景驱动**(4+3+6,当前树含 #164/returnPair 加固/双探测器):
  0 crash、0 bust;静默损坏 17-51 项/轮持续,轮内首败点漂移
  (E2E-031/015/009,均为鼠标/交互场景),与并行会话记录的 23-52 项级联同型。
- **收敛推论**:残余损坏落在双探测器覆盖之外——(a) malloc 缓冲(原生模块
  atui_diff/atui_text 行缓冲,C++ 堆);(b) 活对象的错位写(非释放槽);
  (c) 输出流交错(损坏 hex 上下文紧邻 `\x1b[?1003h` 等鼠标序列,转义序列
  本身完好,毒字节在其前 8-9 字节)。下一收敛手段 = ASan 构建跑场景驱动
  (原生 malloc 缓冲可捕获)+ 输出流交错专项(#140 邻域)。

### 2026-10-12 新波解码(4 份)+ 野指针 Free 守卫落地

- **`011124Z` SIGSEGV(FA `Join`/fsops.al,主线程)**:`Free(0x5AFEC0DEBAADF00D, size=0)`
  ——金丝雀常量本身作为 Free 实参(从已释放 List 读出的陈旧缓冲指针),几何
  `begin=毒值, cap=0` 精确匹配 **`List::FlushIntElements` 对已释放接收者的
  元素向量再扩容**(`InstCallMethodExplicit` 方法派发链,#171 家族)。故障点
  = 探测器自身的 canary 读取(fault addr = canary+8 精确吻合)——探测器缺陷:
  读槽前无野指针守卫。
- **`021829Z` [SLABPOP]**(atui `TerminalBackend::WriteOut` 场景):单 qword 毒写
  链域,毒值 = 另一死 list 槽 canary qword **+2**(字节移位写者第三次形态:
  +1/+9/+2);投毒槽 free-canary 完好 = 已释放未复用干净态,pop 侧对齐复核
  首触引爆 ✓。
- **修复**(默认开):`Free` 在任何槽读取前加野指针守卫(对齐 + 页跨度快查,
  慢路径页表复核)——疯狂实参转 **`[SLABWILD]` 受控引爆**,引爆栈 = 调用方
  = 写者捕获。此后每次 "Free 毒值指针" 都直接给出写者帧。
- 验证:gc/coroutine/pty 全量 204/204/154 绿;FA 场景 1.5 轮高密度 free 零误报。
  场景中段两份启动期 SIGABRT = SysMon 看门狗(与既往波同型,非本守卫)。
- SIGABRT ×8(2026-10-12 早波)= 损坏期 abort(栈回溯不可信),随伴证据。

### 2026-10-13 蓝军验收(野指针 Free 守卫为取证工具,通过)

- **机制审读通过**:快查 `CacheLinkSane` 为既有 deref-free 判定(null 放行 +
  8 字节对齐 + `pageMin/pageMax` relaxed 原子读),慢路径 `pageMutex_` 下权威页表
  复核;`BustNote(8)` 对应 `wild-free` 名册位。所有合法分配基址必 8 对齐且在页内
  ——无误报形态;快查通过但非基址的槽内指针由既有 canary/linkage 探测器兜底,
  行为与守卫落地前一致。
- **复跑零误爆**:`--only gc --fresh` 29/29 双轮(含 `AL_SLAB_TRAP=1` churn,
  守卫与陷阱模式共存面),全程 **[SLABWILD] 零输出**。
- **开销验收**:`benchmark/run.sh --al-only --c-only` 全量正确性 PASS;守卫唯一直接
  作用面 `gc_pause` 持平(99/90 vs 2026-10-12 基线 100,复跑三连 0.09s)——热 Free
  路径两条 relaxed 载入无可测代价;alloc 相关其余行(list_append_pop/set_member/
  char_at 等 +5~10%)处于 baselines 既有跨会话噪声带(char_at 1148-1247、
  set_member 423-590 历史记录),binop_int 离群 143 复跑回落 130,判噪声非回归。
- **结论**:守卫作为 #141 写者捕获工具**验收通过**;本单维持 **open**——闭环仍待
  `[SLABWILD]` 现场 dump 指认真实写者(Join/ScanDir 形态复现即捕获)。

## 2026-10-14 注记:ASan 取证通道修复(工具链阻塞排除)

ASan 构建自 `RegisterSignalAltStack` 落地(2026-10-09)起实际不可用:每线程 256KB
备用信号栈以 `malloc` 分配并经 `sigaltstack` 登记,而 ASan 线程退出钩子
(`AsanThread::Destroy` → `UnsetAlternateSignalStack`)无条件 munmap sigaltstack
登记的地址——malloc 地址非页对齐,munmap EINVAL,进程在首个注册过 altstack 的
pthread(worker/pool)退出时 abort(fibonacci 冒烟输出全对后死在退出窗口)。
已改为 mmap 专属页对齐映射修复(POSIX 通用,Linux ASan 同样受益)。ASan 下的
写入现场捕获面(slab 槽位 poison-on-free → use-after-poison,Free 路径)随之
恢复可用;下游 ASan 版反馈回流的取证通道就绪。
