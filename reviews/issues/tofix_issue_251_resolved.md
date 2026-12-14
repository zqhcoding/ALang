# tofix_issue_251: 首次派发前的 cancel 注入绕过协程体 catch

- **状态**: tofix（2026-11-02 修复合入，2026-11-03 收尾提交，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_251_cancel_before_first_dispatch_20261102.md`；守卫 `tests/coroutine/test_co_cancel_before_first_dispatch.al`

## 定论

取消标志按切片捕获后，在指令 0 的边界注入。协程若从未派发，注入就发生在其体内
try 帧安装之前，handler 搜索看不到 catch。两阶段形态（先跑 A，再创建 B 并立即取消）
下 15/15 确定性故障。

## 修复（两个文件各改一侧）

1. `lang/c/vm/core/coro/slice.cc`：首派发协程的注入延迟到第一个活跃 handler 出现。
   机制是 `cancelDeferToFirstHandler`（logCoroId==0 标记，在本切片赋值之前读取）加
   `cancelInjectWaiting` 窗口。窗口内 frame 的标志保持置位：park 路径的 force-wake
   复查、切片末尾 honest-cancel 的结果丢弃，这两处逻辑继续照常生效。无 try 体的协程
   在 park 边界或完成边界按契约交付。该项与 ee9342dd 的 fast-transport 合并：注入点
   随上游 TrThrow 结构重排调整（merge 冲突时择优，volatile 语义保留）。
2. `lang/c/vm/core/coro/drive.cc`：嵌套泵出口的 fault 重抛原来受 `mnParallel_` 门控。
   单 worker 下，DONE 边界静默记账的 fault（honest-cancel 结果丢弃、切片后 fault 记录）
   无人重抛，`.result` 静默交付 void。现改为两种运行时都无条件重抛：中逃逸的 fault
   走泵 catch 不到此点，因此无双重交付。

## 验证

- 守卫四形态：启动后取消（caughtA）、创建即取消（caughtB）、无 try 体
  （观察者捕获 CancelledError）、未取消对照；
- 契约测试双模式（默认/单 worker）×3 全部通过；修复前单 worker 形态确定性失败；
- `--only coroutine` 全类 4 轮：唯一失败项为已登记的 #256（另行追踪）。
