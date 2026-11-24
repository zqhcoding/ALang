# Issue #318 — [fs/windows·中] 打开文件之上的 rename 报 "permission denied" 而非共享违规身份错误

- **分类**: fs 模块 / Windows（错误映射 × 共享违规身份）
- **风险**: **中**——Windows 上对已被打开的目标文件执行 rename 时，底层
  报 ERROR_SHARING_VIOLATION，但 fs 模块的错误映射把它泛化成了
  "permission denied"；共享违规身份错误（包含冲突路径/操作的身份信息）
  在 Windows 上从不出现。依赖该错误身份做重试/诊断的宿主拿到的是无关
  错误。POSIX 侧语义正常。
- **日期**: 2026-11-24（w2 基线门禁复跑抓获，三个连续轮一致失败）
- **状态**: open

## 观测行为（实测，w2 / Windows 11，bea52460）

```
output\bin\al.exe tests\fs\test_fs_sharing_violation_identity.al
[AL3001] tests/fs/test_fs_sharing_violation_identity.al:42:12: AssertionError:
  rename over an open file raised an unrelated error: rename: permission denied
```

三平台基线轮（fs,gc,coroutine,pty,module,cli,safety）中该守卫在全部
三轮失败，其余 366 项通过。

## 根因方向

`modules/fs` 的 rename 错误映射在 Windows 分支未识别
ERROR_SHARING_VIOLATION（以及 ERROR_ACCESS_DENIED 与共享违规的形态区分），
落入了通用 permission-denied 桶。POSIX 的 EACCES/ETXTBSY 映射路径完好。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe tests\fs\test_fs_sharing_violation_identity.al
# 期望：rename over an open file 的共享违规身份错误（含冲突路径）
# 实际：unrelated error: rename: permission denied
```

## 守卫

`tests/fs/test_fs_sharing_violation_identity.al`（在树内，Windows 转
绿即闭环）。
