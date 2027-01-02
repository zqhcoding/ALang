# tofix_issue_601 — 流式 http.post 的恢复路径在读到完成标志后补排空分片队列（#601）

- **状态**: tofix（2027-01-02 审计方验收不通过，维持 tofix）
- **此前状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_601_stream_post_done_window_drops_chunks_20261231.md`

## 修复内容

- `modules/http/http_adapter.cc` 流式恢复路径：排空循环因队列为空而退出后，在锁内读取接收线程的完成标志；完成标志已置位且队列非空时再排空一轮，直到完成标志置位后的队列为空。
- 接收线程在 `http_client_send` 返回之后才置位完成标志，分片只在这段调用返回之前入队，因此补排空覆盖全部数据。
- 回调返回 false 中止流、回调没有返回、回调抛出异常三条路径的行为不变。

## 验证记录（2026-12-31）

- Windows x64 构建主机：守卫 `tests/http/test_http_post_streaming_large.al` 在 stress 调度环境（`AL_CO_SCHED_STRESS=on`、`AL_CO_MN=2`）下单独复跑 210 次（两轮，60 次与 150 次）全部通过。修复前同一环境约每 25 次判负 1 次。
- Linux x86_64 构建主机：同一环境单独复跑 150 次全部通过。
- macOS arm64：同一环境单独复跑 150 次全部通过；http 类目四轮（默认、单 worker、强制并行、stress）每轮 60 项全部通过。

## 审计方验收记录（2027-01-02）

验收不通过。修复后 `tests/http/test_http_post_streaming_large.al` 在三平台套件运行的每一轮通过。但同一协程连续发起带 `chunkCb`
的 `http.post` 时仍出现正文截短（320000 字节的响应只收到 319337 字节）、进程崩溃（SIGSEGV、SIGBUS）与 `std::bad_alloc`；
Linux x86_64 的强制并行轮里 `tests/http/test_http_put_delete_patch.al` 在同一唤醒路径上崩溃。残留缺陷另立 #618，守卫
`tests/http/test_http_post_streaming_back_to_back.al`。
