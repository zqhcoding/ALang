# issue_581: Windows 沙箱 display=false 缺少显式拒绝，探针仍能建窗

- **类别**: 安全/沙箱（lang/cli/sandbox_win.cc，Windows AppContainer 路线）
- **风险**: 高（沙箱的 display 隔离在 Windows 上整体失守）
- **日期**: 2026-12-28
- **状态**: tofix（2026-12-28 开发方修复完成，待审计方验收）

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

## 修复

- `SetNamedObjectTrustee` 的 `bool grant` 参数改为 `TrusteeMode`
  （Grant/Deny/Revoke），deny 走 `DENY_ACCESS`——authz 的
  SetEntriesInAclW 自动把 deny ACE 排到既有 allow 之前，恰好压过
  stock 的 ALL APPLICATION PACKAGES 授权。
- `display == false` 分支写两条显式 deny（WinSta0 全量显示掩码 +
  Default 桌面全量显示掩码），任一写失败即 fail-closed：无法陈述拒绝
  的沙箱不得放行建窗程序。
- 子进程退出后与创建失败路径均按既有 grant 撤销模式 best-effort 撤销
  deny 项（容器身份按次生成，泄漏的 deny 会伤及后续同命名沙箱）。

## 复现

```
tests\ut 下构建 sandbox_display 并运行（Windows 验证环境）；
修复前 withheld=1，修复后 withheld=0 granted>=1。
```
