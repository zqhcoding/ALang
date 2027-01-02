# tofix_issue_595 — 严格沙箱策略守卫统一临时路径的斜杠（#595）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_595_sandbox_strict_policy_windows_path_escaping_20261230.md`

## 修复内容

`tests/safety/test_safety_sandbox_strict_policy.al` 取临时目录后把反斜杠换成斜杠，策略文档里的路径不再产生非法的
JSON 转义，与其他沙箱守卫一致。

## 验证记录

macOS 构建主机上守卫通过。Windows 构建主机上的结果见本单末尾的验证记录。

## 补充（2026-12-30）

路径修正后守卫在 Windows 上仍判负：`MustPass` 用 `os.system` 启动子进程时写死了 `>/dev/null`，cmd 找不到该路径，
返回码非零。重定向改为按平台选择空设备。

## 审计方验收记录（2027-01-02）

守卫 `tests/safety/test_safety_sandbox_strict_policy.al` 在三平台全量套件运行的每一轮通过（Windows x64 上 13:03 首轮与 14:53
续跑共 5 次）。修复经代码审读确认：守卫把临时目录的路径统一为正斜杠后再写入策略文档，两种写法的路径列表都被接受。

观察见审计报告：Windows 构建主机同时运行另一个项目的作业期间，受治理子进程的启动器在创建子进程之前阻塞 12 秒到 52 秒
以上，守卫因此超出每用例 30 秒的预算；主机只运行套件时没有这个现象，原因尚未定位。
