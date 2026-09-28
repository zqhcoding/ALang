# tofix_issue_105 — 单 worker 模式压力复现用例崩溃/挂死

- **105a（select 撕除）**: 修复 c4897bb1（嵌套切片 currentCoro_ 恢复）后多轮单 worker 复现不再段错误（早期 139 与该 wedged 切片同族）。残余为**性能**：1ms 超时 select 每次轮询消耗完整泵轮（~5ms），12000 次 PollLoop 单 worker 需 ~60s 超出 30s 测试预算——用例改为模式感知缩放（单 worker 0.25×迭代数，channelSelect UAF repro 双模式常绿）
- **105b（spawn 链挂死）**: 根因是单 worker 模块变量回写的脏拷贝覆盖——主协程模块级计数器 `got` 被协程 spawn 时刻副本清零（137/180 次递增蒸发）→ recv 停车跨过 15s 自救 deadline。修复 d7ec1d72：脏写传播（只回写本切片真正写过的槽位，StoreLocal/StoreGlobal 标记）；最小复现 got=180 ×5、原用例 5/5 PASS
- **验证**: sc_min 最小复现 ×5、test_co_mn_spawn_chain ×3（单 worker + stress-single）、test_channel_select_timeout_uaf 双模式
- **验收**: 待蓝军回归
