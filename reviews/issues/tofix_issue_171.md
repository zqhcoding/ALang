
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
