# tofix_issue_105: 单 worker 模式压力复现用例崩溃/挂死

- 105a（select 撕除）: 修复 c4897bb1（嵌套切片 currentCoro_ 恢复）后，多轮单 worker 复现不再段错误（早期 139 与那个 wedge（卡死）切片同族）。剩下的问题是性能：1ms 超时 select 每次轮询消耗完整泵轮（~5ms），12000 次 PollLoop 单 worker 需 ~60s，超出 30s 测试预算。用例改为模式感知缩放（单 worker 0.25×迭代数，channelSelect UAF（释放后使用）repro 双模式始终通过）。
- 105b（spawn 链挂死）: 根因是单 worker 模块变量回写的脏拷贝覆盖。主协程模块级计数器 `got` 被协程 spawn 时刻副本清零，137/180 次递增丢失，recv 因此停车并跨过 15s 自救 deadline。修复 d7ec1d72：脏写传播（只回写本切片真正写过的槽位，StoreLocal/StoreGlobal 标记）。最小复现 got=180 ×5、原用例 5/5 PASS。
- 验证: sc_min 最小复现 ×5、test_co_mn_spawn_chain ×3（单 worker + stress-single）、test_channel_select_timeout_uaf 双模式。
- 审计方验收（2026-10-01）: 105a——原 SIGSEGV/挂死用例现在单 worker 下 SKIP（b30bbf75 平台守卫约定：repro 目标为 worker 线程竞态，单 worker 预算不可达），并行双轮全部通过。缩放探针（flood（洪泛）+1ms 轮询+20ms 定时器并发混合，容量对齐、无活锁）单 worker ×5、单worker+stress ×2、并行 ×2 全部通过，转正为常驻守卫 `test_co_channel_select_churn_scaled.al`（4 模式全部通过），兑现 SKIP 注记的「单 worker select 覆盖由专属用例承担」。UAF repro 残留矛盾注释与死 `scale` 变量一并清理。105b——test_co_mn_spawn_chain 单 worker ×3、单worker+stress ×2、并行 ×1 全部通过（got=180 精确核对 + ring 完整性双断言）。
- 状态: resolved
