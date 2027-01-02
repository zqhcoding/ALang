# tofix_issue_599 — send 只在通道为空时交接，select 就绪扫描先取自己条目上已落地的交接值（#599）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_599_channel_select_landed_handoff_overtaken_20261230.md`

## 修复内容

- `lang/c/vm/core/sync/channel.cc` send：直接交接给已登记接收者的条件增加"缓冲区与孤儿队列都为空"。有更早的值在通道上
  时，send 按普通发送进入缓冲区或挂起，并唤醒已登记的接收者。
- recv 被无值唤醒时不再重新挂起：丢弃登记后重新按序读取通道，通道仍为空才重新挂起。
- select 的就绪扫描在通道锁内先取自己接收条目上已落地的交接值，再看缓冲区、孤儿队列与挂起的发送者。
- `lang/c/vm/channel_notes.h` 的不变量说明同步更新。

## 验证记录（2026-12-30）

- Linux x86_64 构建主机：守卫单独复跑 400 次（默认模式与 `AL_CO_MN=2` 各 200 次）全部通过；修复前约每 40 次判负
  1 次，只加 send 一处修复后约每 100 次判负 1 次。
- macOS arm64 构建主机：守卫单独复跑 300 次（默认模式与 `AL_CO_MN=2` 各 150 次）全部通过。

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`tests/coroutine/test_channel_select_fifo_deadline.al` 在基线构建 `8bbf8df53` 上默认环境 40 次运行判负
1 次（第 89 行）、`AL_CO_MN=2` 下 40 次运行判负 1 次；当前构建两种环境各 40 次全部通过。Linux x86_64 ThreadSanitizer 构建上
压力调度环境的运行退出码 0、没有数据竞争报告。
