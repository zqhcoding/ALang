# issue_581: Windows 沙箱 display=false 缺少显式拒绝，探针仍能建窗

- **类别**: 安全/沙箱（lang/cli/sandbox_win.cc，Windows AppContainer 路线）
- **风险**: 高（沙箱的 display 隔离在 Windows 上整体失守）
- **日期**: 2026-12-28
- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方本轮未能完成验收，维持 tofix）
- **原状态记录**: tofix（2026-12-28 开发方修复完成（第二版方案），待审计方验收）

## 现象

上游批次新增的 `tests/ut/sandbox_display` 在 Windows 验证环境判负：

```
FAIL sandbox_display: the display-withheld sandbox must deny window creation (count 1)
  withheld run tail: DISPLAY-COUNT=1
```

withheld 策略（`"display": false`）下的沙箱内探针进程调用 user32
RegisterClassW + CreateWindowExW 成功建窗，预期应被拒绝（count 0）。
granted 分支（`"display": true`）通过，说明 ACE 写入通道本身可用、
子进程确实运行在容器内。

## 影响

display 拒绝是沙箱四大隔离面之一（fs/net/env/display）。该面在 Windows
上静默失效：沙箱内 GUI 程序仍可接触窗口站/桌面，宿主桌面成为可达面。

## 根因

sandbox_win.cc 的 display 处理只有 grant 半边：`policy.display == true`
时写 WinSta0/Default 的 allow ACE，`false` 时什么都不写，依赖
AppContainer "缺席拒绝"。但 Windows 10+ 的 WinSta0 与 Default 桌面
stock DACL 已向 ALL APPLICATION PACKAGES 授予建窗所需权限（打包应用
生态的基础授权），容器身份的"缺席"压不过这条既有 allow → 建窗成功。
POSIX 侧（sandbox.cc）的对应契约是显式 deny mach-lookup 覆盖 blanket
允许，Windows 侧缺同构的显式 deny 半边。

## 修复（第二版，替换首版 deny 写入方案）

首版对 WinSta0/Default 写显式 DENY ACE（`DENY_ACCESS`，authz 自动排前），
sandbox_display 守卫随之转绿；但同会话多周期后 launcher 自身对 station 的
DACL 写入开始失败（win32 error 5，ACCESS_DENIED）：套件第 1 轮 sandbox_os
通过、第 2 轮起 launcher 在 deny 写入处 fail-closed，独立复跑同败。另有
受限登录会话（ssh/网络登录）的 station 本就不向该令牌授 WRITE_DAC，
deny/grant 写入一律失败——A/B 实测 grant 与 deny 同败于同一调用点。
结论：在会话 station 的 DACL 上做每 spawn 一次的写入，形态本身脆弱
（受限会话直接不可用；同会话反复重写跨周期失效）。

第二版改为 Windows 沙箱的标准形态——私有窗口站：

- `display == false` 时 launcher 以本用户 SID 的 DACL
  （`CreateWindowStationW`）创建私有 station 并在其中建 Default 桌面，
  子进程经 `STARTUPINFO.lpDesktop` 落在该桌面。容器身份对 station/桌面
  无任何授权，deny-by-absence 在自铸 DACL 上成立（不碰会话 station 的
  DACL，无跨周期劣化，受限会话同样可用）。
- 探针的 user32 动态加载后 RegisterClassW/CreateWindowExW 因无 station
  访问被拒，返回 0；display=true 路径维持上游 grant 写入不变。
- station 句柄存活至子进程退出，随句柄关闭一并销毁；创建失败路径
  fail-closed 并清理句柄。
- `SetNamedObjectTrustee` 保留 `TrusteeMode`（Grant/Deny/Revoke）与
  DACL 保护位保留（`SE_DACL_PROTECTED` 经 `PROTECTED_DACL_SECURITY_
  INFORMATION` 写回），grant 路径的重写不再重新启用继承。

## 复现

```
tests\ut 下构建 sandbox_display 并运行（Windows 验证环境）；
修复前 withheld=1，修复后 withheld=0 granted>=1。
```

## 2026-12-31 验证（开发方，Windows 构建主机）

审计方在 SSH 会话（会话 0，没有交互桌面）中运行 `tests/ut/sandbox_display` 得到 SKIP。开发方把该单元测试的构建与运行
放入用户已登录的控制台会话（会话 1）中，经提升权限的计划任务启动，结果：

```
PASS sandbox_display: withheld=0 granted=1
```

`withheld=0` 即显示被拒绝的策略下沙箱子进程建窗数为 0，`granted=1` 即显示被授予的策略下建窗数为 1，私有窗口站方案在
实机上成立。验证前提：该主机上仓库目录不属于登录令牌所有，未提升权限的会话在沙箱启动器为仓库目录授予读访问时即以
`win32 error 5` 失败，到不了显示隔离这一步；因此这项验证必须在提升权限的交互式会话中进行。

## 审计方验收记录（2027-01-02）

本单没有单独的修复单，验收记录写入发现单。Windows x64 构建主机树 `4a01c033d` 的套件运行中 `sandbox_display` 单元测试实际执行
并通过，`tests/safety/test_safety_sandbox_display.al` 在每一轮通过。
