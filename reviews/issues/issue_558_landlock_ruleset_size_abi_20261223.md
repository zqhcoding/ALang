# issue 558：Landlock 规则集大小跟随构建期头文件而非内核 ABI，头文件更新时所有策略失败封闭

- 日期: 2026-12-23
- 状态: resolved（2026-12-30 审计方验收通过）
- 原状态记录: tofix（2026-12-23 开发方修复已落库，等待审计方验收）
- 分类: cli / OS 沙箱（Linux Landlock 后端）
- 风险: 中（在"头文件比内核新"的发行版上，任何 `--sandbox-os` 策略都以
  `Landlock create_ruleset failed` 失败退出；沙箱功能整体不可用）

## 观察到的行为

Linux 验证主机（Deepin 23.1，内核 6.6.84，glibc 2.38）对包含验证运行时的 master
执行沙箱探针：

```
$ output/bin/al --sandbox-os=/tmp/al556policy.json /tmp/al556hi.al
al: sandbox-os: Landlock is unavailable on this kernel
rc=1
```

主机内核未启用 Landlock LSM（`/sys/kernel/security/lsm` 为
`lockdown,capability,yama,safesetid,apparmor,tomoyo,bpf`，无 landlock），后端探测
返回 ABI < 1，失败封闭符合设计。但这台主机的
`/usr/include/linux/landlock.h` 已含 `scoped` 字段（ABI v6，内核 6.12 才引入），
`sizeof(struct landlock_ruleset_attr)` 为 24 字节；若内核启用 Landlock，其 ABI 为
3（16 字节），现有代码以 `sizeof(attr)` 作为
`landlock_create_ruleset` 的 size 参数传入 24 字节，内核按 ABI v4 起拒绝大于自身
结构的大小并返回 EINVAL，所有策略都会以 `Landlock create_ruleset failed`
失败封闭——比上述 LSM 缺失更隐蔽，且无法在这台主机上运行期复现（探针更早失败）。

## 影响

在内核 ABI 与 libc 头文件错位的发行版（常见于 LTS 内核 + 滚动头文件组合）上，
Linux 沙箱后端整体不可用；失败封闭虽然安全，但属于可用性缺陷，违反"平台机制
分别实现、语义一致"的落地目标。

## 根因

`lang/cli/sandbox.cc` 的 Linux 分支以 `sizeof(struct landlock_ruleset_attr)`
作为 syscall 的 size 参数；Landlock 的 ABI 协议要求按运行内核广告的 ABI 版本
裁剪结构大小（字段固定按版本追加在尾部），内核自带的 sandboxer 样例即按
`abi >= 4`、`abi >= 6` 分级计算 size。同时 `handled_access_fs` 无条件包含
ABI v2 才有的 `LANDLOCK_ACCESS_FS_REFER`，在 ABI v1 内核上同样触发 EINVAL。

## 修复

按探测到的 ABI 版本计算 size（v1-3 为 8 字节，v4-5 为 16，v6 起为 24），并按
ABI 屏蔽 handled 访问位与规则访问位；`net: none` 在 Landlock 网络限制不可用的
内核（ABI < 4）上叠加 seccomp 过滤器拒绝创建 Unix 域之外的 socket（BPF 仅拦截
`socket`/`socketpair` 的非 AF_UNIX 族，安装失败即失败退出），使网络约束在
内核 3.5+ 全部可用；`net: all` 不做网络限制。

## 复现测试用例

`tests/safety/test_safety_sandbox_os.al` 与
`tests/safety/test_safety_sandbox_os_net.al` 新增 Linux 分支：先以最小策略探测
后端可用性，Landlock LSM 未启用的主机输出带原因的 SKIP（失败封闭路径本身由
断言保留：`fs.deny` 与 `exec` 白名单在探测前即拒绝）；LSM 启用的主机完整断言
允许路径可写、读集合外不可读写、应用目录只读、子进程继承、`net: none` 拒绝
回环连接、`net: all` 放行。本验证主机（LSM 未启用）的实际结果为两条 SKIP 与
全部失败封闭断言通过；ABI 裁剪逻辑按内核 sandboxer 样例的做法构造，在
LSM 启用的主机上待验收。
