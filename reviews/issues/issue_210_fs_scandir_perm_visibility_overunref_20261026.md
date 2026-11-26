#210 — [fs/内存安全 · 低-中] Linux ASan 构建：scandir 权限可见性轮询超时，与 OVERUNREF 过度释放报错点同场出现（test_fs_scandir_iterate_denied）

- **类别**：fs 模块 / 引用记账（Linux ASan 构建上的残留问题）
- **风险**：低-中（一个 fs 测试在 Linux ASan 构建上必然失败（红）；同场出现可确认的
  过度释放报错点，与 #171 的风暴场景、#208 的竞态范围相邻，需要甄别）
- **日期**：2026-10-26
- **状态**: resolved（2026-10-31 Ubuntu 主机复测，两项指标消失：挂载检查的 skip 正确接管，GC 记账批次已覆盖；状态行于 2026-11-16 审计对齐）

## 观测行为（实测，Linux x86_64 ASan 构建，独占机器）

`tests/fs/test_fs_scandir_iterate_denied.al` rc=1（main + single-worker 两轮一致）：

```
[OVERUNREF]   bt[14] pc=0x60bc3aa81319        ← 过额释放爆点多帧在场
tests/fs/test_fs_scandir_iterate_denied.al:60:11: RuntimeError:
  chmod 0 never became visible on the locked dir
```

- 测试自建目录，chmod 0，再轮询等待权限生效，最终超时抛错。line 60 的断言是
  测试自身设置的。
- 同场出现 REFREC 的 `[OVERUNREF]` 多帧（RecordRealOverUnref，真实的过度释放
  信号）。scandir 迭代的 churn（反复创建并丢弃对象）触发引用计数收支失衡，
  与 #171 的 fixture 风暴（19,829 条）、#208 的竞态范围形态相邻。
- 注意：仓库目录位于某个数据盘挂载点上。chmod 可见性超时需要先
  排除挂载选项等环境因素，再回到 VM 的目录句柄与权限缓存逻辑。

## 复现

```bash
# Linux ASan 构建（build.sh -A）：
timeout 60 output/bin/al tests/fs/test_fs_scandir_iterate_denied.al   # rc=1
```

## 修复判据

Linux ASan 构建 rc=0；OVERUNREF 不再出现报错点，或其报错点可归因为已判定缺陷的已知表现。
