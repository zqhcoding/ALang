# Issue #318: [fs/windows·中] 打开文件之上的 rename 报 "permission denied" 而非共享违规身份错误

- **分类**: modules/fs（Windows errno 映射层）。这是错误分类缺陷。
- **风险**: 中。Windows 上对已被打开的目标文件执行 rename 时，底层报
  ERROR_SHARING_VIOLATION，但 fs 模块的错误映射把它泛化成了 "permission denied"；
  共享违规身份错误（包含冲突路径、操作的身份信息）在 Windows 上从不出现。
  依赖该错误身份做重试或诊断的宿主拿到的是无关错误。POSIX 侧语义正常。
- **日期**: 2026-11-24（Windows 基线门禁复跑时发现，三个连续轮一致失败）
- **状态**: closed（2026-11-24 判定为 #277 的重复立案）。同一缺陷已由
  `reviews/issues/issue_277_fs_windows_sharing_violation_mapping_20261108.md`
  承载；该单 2026-11-20 的 Windows 实机重开节记录了更深的根因排查：MoveFileExW 对
  「rename 覆写被占用目标」报 ERROR_ACCESS_DENIED 而非 SHARING_VIOLATION，
  以及独占探测的修复方向。当日开发方按 #277 方案修复：rename/removeFile 的
  EACCES 失败点补做独占 CreateFileW 身份探测，命中共享违规即改抛带身份的
  FileInUseError。本单证据并入 #277，守卫同为一对。

## 观测行为（实测，Windows 11，bea52460）

```
output\bin\al.exe tests\fs\test_fs_sharing_violation_identity.al
[AL3001] tests/fs/test_fs_sharing_violation_identity.al:42:12: AssertionError:
  rename over an open file raised an unrelated error: rename: permission denied
```

三平台基线轮（fs,gc,coroutine,pty,module,cli,safety）中该守卫在全部
三轮失败，其余 366 项通过。

## 根因方向

`modules/fs` 的 rename 错误映射在 Windows 分支未识别
ERROR_SHARING_VIOLATION（也没有区分 ERROR_ACCESS_DENIED 与共享违规两种形态），
归入了通用的 permission-denied 分类。POSIX 的 EACCES/ETXTBSY 映射路径完好。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe tests\fs\test_fs_sharing_violation_identity.al
# 期望：rename over an open file 的共享违规身份错误（含冲突路径）
# 实际：unrelated error: rename: permission denied
```

## 守卫

`tests/fs/test_fs_sharing_violation_identity.al`（已在树内，Windows 转
绿即闭环）。
