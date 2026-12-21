# Issue #330: [pty/Windows·中] DA1 应答移出注册锁后新增「句柄值 use-after-close 复用」竞态窗口：响应字节可写入无关对象

- **分类**: pty / `c31ba2e2e`（#319 死锁修）引入的句柄生命周期竞态窗口
- **风险**: **中**（Windows 实机竞态，静态证据确凿；危害是把 5 字节
  `ESC[?6c` 应答错投递进无关句柄（文件/管道/套接字），污染下游数据）
- **日期**: 2026-11-25（审计方审计 c31ba2e2e 逐 diff）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_330_resolved.md`）。原状态记录：**tofix（2026-11-27，待审计方验收；Windows 实机守卫通过）**

## 复现测试用例

没有可持久化的守卫用例：这需要 Windows 实机上 responder 解锁-写入与
unregister-close 的毫秒级交错，无法确定性构造；时序窗口以代码证据定论，
开发方修复后由 pty 聚焦套件（DA1 守卫族）回归覆盖。

## 源码证据

- `modules/pty/da1_handshake.cc:43-60` `Da1Unregister`：锁内摘表、**锁外
  `CloseHandle(pipe)`**。
- `modules/pty/da1_handshake.cc:161-177`：应答方在锁内拷贝 `e.pipe` 句柄值，
  再 `lock.unlock()`，然后循环执行 `WriteFile(pipe, ...)`。
- 交错序列：A 拷贝句柄值后解锁；B 完成 erase+CloseHandle；A 以**已关闭的
  句柄值**继续 WriteFile。Windows 句柄值关闭后立刻可以被进程内任意新对象
  复用（值相同），写操作不保证失败。代码注释「a close racing the write only
  fails the write」在复用场景不成立。
- 修复前的形态（写入时持锁）以 erase 为硬顺序屏障，没有这个窗口；本竞窗是
  新引入的。

## 修复方向建议

应答写与 close 之间建立引用计数顺序：登记表存句柄**副本**（`DuplicateHandle`
入进程），应答方用完 `CloseHandle` 自己的副本；或在 erase 前把 close 移入锁内，
并接受原注释警告的权衡（CloseHandle 不阻塞背压，入锁代价可控；被证伪的是
WriteFile 入锁，不是 CloseHandle 入锁）。

**验收标准**：Windows 实机 pty DA1 守卫族 + burst churn（反复创建并丢弃对象）
采样零错投递；时序论证写入 tofix 档案。
