# tofix_issue_251 — 首次派发前的 cancel 注入绕过协程体 catch

- **状态**: tofix（2026-11-02 修复落树，2026-11-03 收口提交，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_251_cancel_before_first_dispatch_20261102.md`；守卫 `tests/coroutine/test_co_cancel_before_first_dispatch.al`

## 定案

取消标志按切片捕获后在**指令 0 边界注入**——协程从未派发时，注入发生在
体内 try 帧安装之前，handler 搜索看不到 catch：两阶段形态
（先跑 A 再创建即取消 B）15/15 确定性故障。

## 修复（双面）

1. `lang/c/vm/core/coro/slice.cc`——首派发协程的注入延迟至**首个活 handler
   出现**：`cancelDeferToFirstHandler`（logCoroId==0 标记，先于本切片赋值
   读取）+ `cancelInjectWaiting` 窗口；窗口内 frame 旗标保持置位（park 路径
   的 force-wake 复查与切片末 honest-cancel 结果丢弃继续履约）；无 try 体
   在 park 边界或完成边界按契约交付。与 ee9342dd 的 fast-transport 合并：
   注入点随上游 TrThrow 结构重排（merge 冲突择优，volatile 语义保留）。
2. `lang/c/vm/core/coro/drive.cc`——嵌套泵出口的 fault 重抛原被
   `mnParallel_` 门控：单 worker 下 DONE 边界静默记账的 fault（honest-cancel
   结果丢弃、切片后 fault 记录）无人重抛，`.result` 静默交付 void。改为双
   运行时无条件重抛（中逃逸 fault 走泵 catch 不到此点，无双重交付）。

## 验证

- 守卫四形态：启动后取消（caughtA）、创建即取消（caughtB）、无 try 体
  （观察者捕获 CancelledError）、未取消对照；
- 契约测试双模式（默认/单 worker）×3 全绿（修复前单 worker 确定性红）；
- `--only coroutine` 全类 4 轮：唯一红为已立案的 #256（另行追踪）。
