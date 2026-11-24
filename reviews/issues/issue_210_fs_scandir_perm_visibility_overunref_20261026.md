#210 — [fs/内存安全 · 低-中] Linux ASan 面：scandir 权限可见性轮询超时 + OVERUNREF 爆点同场（test_fs_scandir_iterate_denied）

- **类别**：fs 模块 / 引用记账（Linux ASan 面残留）
- **风险**：低-中（单一 fs 测试在 Linux ASan 构建确定性红；同场出现诚实过额释放爆点，
  与 #171 风暴面/#208 竞态域相邻，需甄别）
- **日期**：2026-10-26
- **状态**: resolved（2026-10-31 Ubuntu 主机 复测双指标消失：挂载 skip 正确接管 + GC 记账批次覆盖；状态行 2026-11-16 审计对齐）

## 观测行为（实测，Linux x86_64 ASan 构建，独占机器）

`tests/fs/test_fs_scandir_iterate_denied.al` rc=1（main + single-worker 两轮一致）：

```
[OVERUNREF]   bt[14] pc=0x60bc3aa81319        ← 过额释放爆点多帧在场
tests/fs/test_fs_scandir_iterate_denied.al:60:11: RuntimeError:
  chmod 0 never became visible on the locked dir
```

- 测试自建目录 → chmod 0 → 轮询等待权限生效 → 超时抛错（line 60 为测试自
  布防）。
- 同场 REFREC 的 `[OVERUNREF]`（RecordRealOverUnref，真实过额释放信号）多帧——
  scandir 迭代 churn 触发 rc 收支失衡，与 #171 fixture 风暴（19,829 条）、
  #208 竞态域形态相邻。
- 注意：仓库目录位于 `/media/zqh/data/...` 数据盘挂载——chmod 可见性超时需先
  排除挂载选项等环境因素，再回到 VM 的目录句柄/权限缓存面。

## 复现

```bash
# Linux ASan 构建（build.sh -A）：
timeout 60 output/bin/al tests/fs/test_fs_scandir_iterate_denied.al   # rc=1
```

## 修复判据

Linux ASan 构建 rc=0；OVERUNREF 零爆点或归因为既判缺陷的已知投影。
