# tofix_issue_600 — permission_broker 单元测试的 Windows 分支按 MSVC 规则改写（#600）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_600_permission_broker_ut_msvc_build_20261230.md`

## 修复内容

- `tests/ut/permission_broker/test_permission_broker.cc` 的 Windows 分支：无效句柄常量改为 `const` 初始化，`JoinPath` 经宽字符
  路径拼接后转回 UTF-8，进程与线程句柄改用 `hProcess` 与 `hThread`，包含列表补上 `<fcntl.h>`，新增 `WriteReportLine`
  向整数文件描述符写报告。
- 其他平台的代码路径只有 `JoinPath` 的返回表达式改动（`string()` 代替已弃用的 `u8string()`）。

## 验证记录（2026-12-30）

- Windows 构建主机：用运行器的编译命令单独构建，链接语言运行时归档后 10 项全部 PASS，退出码 0。修复前同一命令报
  五类编译错误。
- macOS 构建主机：用例源文件语法检查通过。

## 审计方验收记录（2027-01-02）

Windows x64 构建主机树 `4a01c033d` 的套件运行中 C++ 单元测试全部构建并通过（29/29），`permission_broker` 单元测试的 MSVC
分支没有构建错误。
