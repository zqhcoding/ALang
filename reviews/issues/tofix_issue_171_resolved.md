
## 2026-10-16 终态：native 持有可见性修复（共享 retainer 注册表）

根因链到这里已经闭合。TSan 追出并修掉的四类问题之外，sweep-live 的大量输出指向最后一类
持有者：模块 API 的 thread_local retainer 集合（按文档约定，CallFunction 的结果要"作为 GC
trace root"保护起来）。收集 barrier 的线程只 trace 自己线程上的集合，其它线程（也就是
native 回调所在的线程）retained 的对象对 mark 阶段全部不可见，于是被 sweep 释放
（refcount>0 对非字符串对象并不豁免），留下陈旧的 LangSlot。这个机制和 #186 的
temp-root 跨线程不可见问题是同一个。

修复过程（先用 `88e46a15` 的 flag 方案，最终形态是 `8339c910` 的共享注册表）：
- `88e46a15` 用 header flag 实现 keep-alive。方向是对的，但有两个缺陷：由 Make 创建的
  迭代器被永久豁免 sweep（destroy 回调永远等不到，test_native_iterator 确定性失败）；
  ConvertLangSlotToVmSlot 的"消费一次就清除"会破坏借用的语义（SetAttr/CallFunction 的实参
  会复用同一个槽，清掉标志就等于剥掉保护）；
- `8339c910` 撤销 flag 方案，改成用 mutex 保护的共享 retainer 集合（和 #186 用的是同一种
  做法）：GcMarkRoots 在互斥保护下快照全部 retained 对象并 trace，ReleaseObject 和 VM
  关停时清除。迭代器 destroy 测试转为通过；FA 的长时间连续压测负载（stress + GC1 + 终端
  事件）在 ASan 下跑 3 轮、release 下跑 2 轮都没有问题，SWEEPLIVE 从 ~170 降到 4-16。

闭环判据的当前状态：树内的放大器配方全部干净；下游 A/B（e2e_code_editor_wheel + 8 轮
静默 + 四网零命中）还要等审计方或下游复核。#137/#141 的同族问题也由这个修复一起
闭合（retainer 可见性 + TSan 批次）。

## 2026-10-16 追加：放大器配方 + 修复后仍复现的残余写者（排查继续）

可以确定性复现的负载（本次会话写好，每轮约 70s，命中率高）：

```bash
cd <freeaccess-checkout>
AL_MODULE_PATH=<atui>/native/lib AL_PATH=<同> AL_MEM_DEBUG=1 \
AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1 ASAN_OPTIONS=abort_on_error=1:detect_leaks=0 \
AL_BIN=<alang>/output/bin/al SOAK_TAG=t1 timeout 150 \
  <alang>/output/bin/al <审计方 worktree 的 fa_soak137.al 探针，未落树>
# 驱动：pty 保活 60s + 每 90ms 鼠标移动/点击/方向键事件流，然后 'q' 退出；
# 子进程异常退出即命中（exit 非零）。注意 macOS 信号号：SIGBUS=10、SIGSEGV=11。
```

修复后的二进制（39b19bec，包含 ad1d86bc 的竞态修复批次）上的三份现场记录：

1. SLABPOP pop-linkage bust（034915Z，ASan）：handedOut=0x10e0b2d10（256B 桶）
   的缓存链读出 `newHead=0x2`，也就是有一个小整数被写进了已经释放的节点。前一个相邻节点是
   仍然活着的 MouseEvent（offset-0 是 2，能看见 "MouseEven/t" 这些字节）；被弹出的节点自己的
   头部看起来像活对象（refcount=3、marked=1、className="list"）。形态上要么是同一个节点被归还了
   两次，要么是陈旧写入。vm frame：主线程 App::RunOnce pc=146。
2. SLABDEAD dead-object unref（032907Z，用户交互会话）：96B 的 list-Object 被
   rc 释放之后又被 unref 一次。同一轮 sweep-live 的环形记录里有 17 个对象 refcount>0
   却被 sweep 掉了（MouseEvent×3、dict(65)、Rect、Style(9)、BorderSpec、TextStyle、list、
   AppEvent，都是事件和控件的载荷类型）。
3. SIGBUS 静默死亡（release 构建，没有转储也没有输出）：这是现场信息采集的缺口。
   pop-linkage bust 已经补上了指令飞行记录器（AL_FRAME_REC=1 时输出崩溃线程最后 64 条
   派发指令），但 SIGBUS 处理链在 release 构建的这种形态下没有留下任何记录，还需要补。

已经排除的方向：MarkProcessOne 的同步负载不对称（注册表 walk 已覆盖
chanData/generatorHf/scopeData，代码核验过）；懒缓存、等待槽、容器快路径和现场记录环
（ad1d86bc 已修，TSan 报 0 race）；#188 常量池；TRAP 判据（trap-churn 负载干净）。

下一步（复现配方已经能确定性命中）：先修 SIGBUS 的现场采集链，再用放大器抓到写者的调用栈。
闭环判据 = 本配方 20 轮零异常 + 下游 A/B。

## 审计方验收补记（2026-10-26，缩小规模的验收受阻的定论 + 大量 OVERUNREF 的证据）

- 树内的放大器脚本 fa_soak137.al 确认不存在：它是开发方会话的本地文件，没有提交进仓库。
  本轮改用树内的 `fa_ab171_probe.al` + `fa_ab171_app.al` 重建等效的 A/B（滚轮注入 5 次，R0 帧门槛）。
- 放大器被下游代码变动破坏：HEAD（712e937a）、翻转提交（8008807b）和开发方的干净
  基线（8339c910）三个臂全部在启动阶段死在同一处 atui 应用层的 AttributeError
  （`atui/widget/code.al:618`：`_provider` 没有初始化，由 10-23/24 的 tab-stop/gutter
  新代码路径引入；当时 atui HEAD 是 296e1b1，2026-10-26）。也就是说 fixture 与当前的 atui 树
  不兼容，和 VM 无关（换成旧 VM 也一样死）。在 atui 修好这个初始化之前，放大器用不了。
- 大量 OVERUNREF 的证据（只作记录，受下游漂移的告警约束）：HEAD 的 cycle 默认臂在死前产生
  19,829 条 `[OVERUNREF]`（first over-release），这是 a4880241 的如实上报过度释放的信号，
  112KB pty 输出之后进程死亡；`AL_GC_CYCLE=0` 的臂没有 OVERUNREF（只有启动期的 AttributeError）。
  这一大串记录可能只是启动失败时反复创建并丢弃对象的次生现象（对应上面的漂移告警），
  也可能是环回收模式释放路径上独立存在的问题。开发方把 atui 树切回 10-16 前后的版本
  （checkout）再跑一遍就能分辨。出问题那一处的 backtrace 没有符号化（release 构建），
  可以用仓库里已有的 REFREC 工具链取。
- 终验路径不变：本单闭环仍以下游 A/B + 8 轮静默 + 四网零命中为准（缩小规模的验收受阻
  不改变判据）；代码层面（共享 retainer 注册表 8339c910）审计方的 diff 审读已经通过。
