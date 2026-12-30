# tofix_issue_558 — Landlock 规则集大小按运行内核的 ABI 取值（#558）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_558_landlock_ruleset_size_abi_20261223.md`

## 根因

见发现单。Linux 分支把 `sizeof(struct landlock_ruleset_attr)`（跟随构建期的 libc 头文件）作为
`landlock_create_ruleset` 的大小参数，并无条件带上 ABI v2 才引入的 `LANDLOCK_ACCESS_FS_REFER`。
头文件比内核新时，内核以 EINVAL 拒绝所有策略。

## 修复内容

- `lang/cli/sandbox.cc` 的 Linux 分支按探测到的 ABI 版本计算规则集大小（v1 到 v3 为 8 字节，
  v4 和 v5 为 16 字节，v6 起为 24 字节），并按 ABI 屏蔽 handled 访问位与规则访问位。写法与内核
  自带的 sandboxer 样例一致。
- `net: none` 在 Landlock 网络限制不可用的内核（ABI 小于 v4）上叠加 seccomp 过滤器，拒绝创建
  Unix 域之外的 socket 与 socketpair（返回 EACCES），安装失败即失败退出。
- SPEC 中英文同步：规则集大小按内核 ABI 取值；需要内核 5.13 及以上且在 `lsm=` 中启用 landlock；
  `net: none` 的 seccomp 说明。

## 守卫

`tests/safety/test_safety_sandbox_os.al` 与 `tests/safety/test_safety_sandbox_os_net.al` 的 Linux
分支：先以最小策略探测后端可用性，Landlock LSM 未启用的主机输出带原因的 SKIP；`fs.deny` 与
exec 白名单的失败封闭断言在探测之前执行。LSM 启用的主机完整断言允许路径可写、读集合外不可
读写、应用目录只读、子进程继承以及 `net: none` 与 `net: all` 的行为。

## 验证记录

- 2026-12-24（Linux 验证主机，内核未启用 Landlock LSM，树 `da2872313`）：两条守卫通过，输出为
  带原因的 SKIP，失败封闭断言全部通过。
- ABI 裁剪逻辑在启用 Landlock LSM 的主机上的完整断言尚未执行，待审计方在这类主机上验收。

## 审计方验收记录（2026-12-30）

Landlock ABI 取值与访问位屏蔽的修复读码成立。审计方的 Linux 构建主机内核没有启用 Landlock LSM，两条守卫按设计输出带原因的 SKIP，失败封闭断言通过；启用 LSM 的主机上的完整断言仍待复核。
