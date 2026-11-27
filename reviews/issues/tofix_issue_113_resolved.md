# tofix_issue_113: 取消停泊协程 + 帧消亡 + 共享实例闭包 → 堆损坏（GC/slab 竞态）

（补录：开发方修复随 `3dc4f44b`/`59036c70`/`3ef57319` 合入时未及立档，审计方依据提交证据补录。原编号 #108
与 fault-escape 单冲突，2026-09-30 改号 #113。）

- **根因**: 两类排序危害叠加。① 采集器内部竞态：stats 走查持有 registerMutex_，而 SweepPhase 以无锁裸指针
  把对象从链表摘除，OnAlloc 触发的走查可能遍历刚被摘除的已释放节点；ReleaseAll 在清子槽之前先释放对象，
  析构 ~Slot 的 GcUnref 可能触到同轮 newest-first 循环中更早释放的对象槽。② slab 线程缓存只进不出：
  某线程释放的槽对其他线程不可见，M:N 下主线程 GC 扫掠囤积全部释放槽、worker 线程持续新开 slab 页，
  RSS 随跨线程交接累积增长。
  "取消停泊 + 帧消亡 + 共享实例闭包"的 churn（反复创建并丢弃对象）形状（issue_113 复现测试）叠加在
  这两类问题上，表现为 GC 标记/分配路径 SIGSEGV。
- **修复**: ① stats 采样移至 Collect 末尾单次执行；ReleaseAll 先清全部子槽再释放对象（对齐 SweepPhase 次序）。
  ② 线程缓存按桶记数，越过高水位时把盈余的一半归还给共享 freelist，Refill/SpliceToCache 计数联动；
  `AL_SLAB_VERIFY` 环境门控诊断钉外来缓存指针。③ `3ef57319` mem_suite 判定改对照分配器工件，
  收敛 macOS VmRSS 监控噪声咨询项。
- **审计方验收（2026-09-30，macOS arm64 release，c25c3d10）**: 复现协议 8 连跑 8/8 干净（修复前 2/8 SIGSEGV）；
  全量套件 3 轮全绿（gc 类目 + mem_suite，92-95s 包含在内）；详见 issue_113 验收节。
- **状态**: resolved
