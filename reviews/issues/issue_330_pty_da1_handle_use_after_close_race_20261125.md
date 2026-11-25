# Issue #330 — [pty/Windows·中] DA1 应答移出注册锁后新增「句柄值 use-after-close 复用」竞窗——响应字节可写入无关对象

- **分类**: pty / `c31ba2e2e`（#319 死锁修）引入的句柄生命周期竞窗
- **风险**: **中**（Windows 实机竞态，静态实锤；危害=错交付 5 字节
  `ESC[?6c` 进无关句柄——文件/管道/套接字，可污染下游数据面）
- **日期**: 2026-11-25（蓝军审计 c31ba2e2e 逐 diff）
- **状态**: **open**

## 复现测试用例

无落盘守卫：需要 Windows 实机上 responder 解锁-写入与 unregister-close 的
毫秒级交错，非确定性构造；时序窗口以代码证据定案，红方修复后由
pty 聚焦套件（DA1 守卫族）回归覆盖。

## 源码证据

- `modules/pty/da1_handshake.cc:43-60` `Da1Unregister`：锁内摘表、**锁外
  `CloseHandle(pipe)`**。
- `modules/pty/da1_handshake.cc:161-177`：应答方锁内拷贝 `e.pipe` 句柄值 →
  `lock.unlock()` → 循环 `WriteFile(pipe, ...)`。
- 交错序列：A 拷贝句柄值 → 解锁；B 完成 erase+CloseHandle；A 以**已关闭的
  句柄值**继续 WriteFile。Windows 句柄值关闭后即刻可被进程内任意新对象复用
  （值相同），写不保证失败——代码注释「a close racing the write only fails
  the write」在复用场景不成立。
- 修复前形态（写持锁）以 erase 为硬序屏障，无此窗——本竞窗为新引入。

## 修复方向建议

应答写与 close 之间建立引用序：登记表存句柄**副本**（`DuplicateHandle` 入
进程），应答方用完 `CloseHandle` 自己的副本；或 erase 前把 close 移入锁内
并接受原注释警告的权衡（CloseHandle 不阻塞背压，入锁代价可控——被证伪的是
WriteFile 入锁，不是 CloseHandle 入锁）。

**验收标准**：Windows 实机 pty DA1 守卫族 + burst churn 采样零错交付；
时序论证写入 tofix 档案。
