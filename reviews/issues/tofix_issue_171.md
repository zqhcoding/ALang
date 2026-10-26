
## 2026-10-16 终态：native 持有可见性修复（共享 retainer 注册表）

**根因链闭合**：TSan 追猎的四类修复之外，sweep-live 洪流指向最后一类持有者——
模块 API 的 **thread_local retainer 集合**（CallFunction 结果按文档契约"作为 GC
trace root"保护）。barrier 收集者只 trace 自己线程的集合，其它线程（native
回调所在线程）retained 的对象全部对 mark 不可见 → sweep 释放（refcount>0 不豁免
非字符串）→ 陈旧 LangSlot。**与 #186 的 temp-root 跨线程盲区同款机制**。

**修复（`88e46a15` flag 方案 → `8339c910` 共享注册表终态）**：
- `88e46a15` 以 header flag 实现 keep-alive——方向正确但有两个缺陷：Make-created
  迭代器永久豁免 sweep（destroy 回调饿死，test_native_iterator 确定性红）+
  ConvertLangSlotToVmSlot 的"消费即清"误伤借用语义（SetAttr/CallFunction 实参
  复用同槽，清标志 = 剥保护）；
- `8339c910` 撤销 flag，改为 **mutex 保护的共享 retainer 集合**（#186 同款
  模式）：GcMarkRoots 在互斥下快照全量 retained 对象并 trace，ReleaseObject/
  VM 关停清除。迭代器 destroy 测试转绿，FA 放大器浸泡（stress + GC1 + 终端
  事件）ASan ×3 与 release ×2 全净、SWEEPLIVE 从 ~170 降至 4-16。

**闭环判据状态**：树内放大器配方全净；下游 A/B（e2e_code_editor_wheel + 8 轮
静默 + 四网零命中）待蓝军/下游复核。#137/#141 的同族面一并由本修复闭合
（retainer 可见性 + TSan 批次）。

## 2026-10-16 追加：放大器配方 + 修复后仍复现的残余写者（追猎继续）

**可确定性复现的负载**（本会话落地，~70s/轮，命中率高）：

```bash
cd <freeaccess-checkout>
AL_MODULE_PATH=<atui>/native/lib AL_PATH=<同> AL_MEM_DEBUG=1 \
AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=1 ASAN_OPTIONS=abort_on_error=1:detect_leaks=0 \
AL_BIN=<alang>/output/bin/al SOAK_TAG=t1 timeout 150 \
  <alang>/output/bin/al <alang>/agent/fa_refill_av/fa_soak137.al
# 驱动：pty 保活 60s + 每 90ms 鼠标移动/点击/方向键事件流，然后 'q' 退出；
# 子进程异常退出即命中（exit 非零）。注意 macOS 信号号：SIGBUS=10、SIGSEGV=11。
```

**修复后二进制（39b19bec，含 ad1d86bc 竞态批次）上的三张现场**：

1. **SLABPOP pop-linkage bust**（034915Z，ASan）：handedOut=0x10e0b2d10（256B 桶）
   的缓存链读出 `newHead=0x2`——小整数写入已释放节点；prev 邻居 = **活 MouseEvent**
   （offset-0 = 2，"MouseEven/t" 字节可见）；被弹节点自身头部形似活对象
   （refcount=3、marked=1、className="list"）——**双重归还或陈旧写**形态。
   vm frame：主线程 App::RunOnce pc=146。
2. **SLABDEAD dead-object unref**（032907Z，用户交互会话）：96B list-Object 被
   rc 释放后再次 unref；同轮 **sweep-live 环记录 17 个 refcount>0 却被 sweep 的
   对象**（MouseEvent×3、dict(65)、Rect、Style(9)、BorderSpec、TextStyle、list、
   AppEvent——事件/控件载荷形态）。
3. **SIGBUS 静默死亡**（release 构建，无转储无输出）：取证缺口——pop-linkage bust
   已补接指令飞行记录器（AL_FRAME_REC=1 时输出受害线程最后 64 条派发指令），
   SIGBUS 处理链在 release 的该形态下未留档，待补。

**已排除的面**：MarkProcessOne 的同步负载不对称（注册表 walk 已覆盖
chanData/generatorHf/scopeData——代码核验）；懒缓存/等待槽/容器快路径/取证环
（ad1d86bc 已修，TSan 0 race）；#188 常量池；TRAP 判据（trap-churn 干净）。

**下一步**（追猎配方已具备确定性）：SIGBUS 取证链修复 → 放大器下抓写者栈 →
闭环判据 = 本配方 20 轮零异常 + 下游 A/B。

## 蓝军验收补记（2026-10-26，缩比验收受阻定案 + 风暴面证据）

- **树内放大器（fa_soak137.al）确认缺失**：系红方会话本地工件、未入树；本轮以树内
  `fa_ab171_probe.al` + `fa_ab171_app.al` 重建等效 A/B（滚轮注入 ×5，R0 帧门槛）。
- **放大器被下游漂移击穿**：HEAD（712e937a）、翻转提交（8008807b）、以及红方干净
  基线（8339c910）三臂全部在 boot 期死于同一处 **atui 应用层 AttributeError**
  （`atui/widget/code.al:618`：`_provider` 未初始化——10-23/24 的 tab-stop/gutter
  新代码路径引入；atui HEAD 296e1b1 2026-10-26）。即 fixture 与当前 atui 树不兼容，
  与 VM 无关（旧 VM 同死）。**放大器在 atui 修复该初始化前不可用。**
- **风暴面证据（仅记录，受漂移告警约束）**：HEAD cycle 默认臂在死前产生
  **19,829 条 `[OVERUNREF]`（first over-release）**（a4880241 的诚实过额释放信号），
  112KB pty 输出后死；`AL_GC_CYCLE=0` 臂零 OVERUNREF（仅 boot AttributeError）。
  该风暴可能为 boot 失败churn 的次生显形（漂移告警），也可能为环模式自由路径的
  独立面——红方以钉版 atui 树（checkout 至 10-16 前后）复跑即可甄别；爆点
  backtrace 未符号化（release），REFREC 工具链在案可取。
- **终验路径不变**：本单闭环仍以下游 A/B + 8 轮静默 + 四网零命中为准（缩比受阻
  不改变判据）；代码面（共享 retainer 注册表 8339c910）蓝军 diff 审读已通过。
