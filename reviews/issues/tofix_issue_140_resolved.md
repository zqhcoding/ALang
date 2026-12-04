# tofix_issue_140: test_co_intrinsic_io.al 双重投喂形态在当前 stdin 队列语义下不可满足（Windows 默认轮固定红点）

- **根因**: 7725a4a7（stdin EOF 语义统一）为四个协程读取对**追加**了主协程
  预投喂（closed-stdin 下 EOF 标记会跑赢 feeder 的投喂），但**保留了原 feeder
  协程**（各自再 feedInput 同槽位同内容）——每槽位被投喂两次：读取消费的是
  预投喂，feeder 的副本永久停留在队首，毒化下一读取链（readLine 逐条累积至换行，
  `c3` 实测得 `"Xhello line\n"`）。stress 轮偶过是激进抢占把未消费的字节改道进
  单字节 drain（1-of-5 抖动，非稳定通路）。该形态在当前队列语义下不可满足，
  属测试设计遗留问题，VM 实现无实证缺陷。
- **修复**（`abccf0c3`，`tests/coroutine/test_co_intrinsic_io.al`）: 按单据
  方向 1 重设计——保留主协程确定性预投喂，删除四个 feeder 协程；文件头注释
  说明设计约束与理由。「协程上下文调用 feedInput」的覆盖由
  `test_co_input_prompt_once.al`（其 child 在活跃协程中 feedInput）承载，
  不丢覆盖面。不改共享读语义（DrainInputQueueBytesLocked /
  ConsumeInputQueueLine 未动）。
- **验证**: 本机默认/单 worker/stress 三模式全绿；**win-host 实机默认轮通过**
  （原 Windows 固定红点形态）；coroutine 类目三模式 153/153 ×3。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 README.md 7.7）
