# issue_600: permission_broker 单元测试在 Windows 上无法构建

- **类别**: 测试基建（`tests/ut/permission_broker/test_permission_broker.cc`）
- **风险**: 低（Windows 构建主机的全量套件主轮固定判负 `ut/permission_broker`；该用例的 Windows 分支入库后没有在 MSVC 下
  编译通过，权限代理客户端在 Windows 上没有被该用例覆盖）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Windows 构建主机的全量套件中发现并修复，待审计方验收）

## 现象（Windows 构建主机，release 构建）

全量套件的单元测试轮输出：

```
  Building permission_broker ...
    Build failed for permission_broker
```

主轮 1805 项中 1802 项通过，判负三项：`ut/permission_broker`、`cli/test_cli_verify_timed_waits.al`（#596）、
`safety/test_safety_sandbox_strict_policy.al`（#595）。后两项已单独立单修复。

按运行器同一条编译命令单独编译该用例，MSVC 报五类错误：

```
test_permission_broker.cc(55): error C2131: 表达式的计算结果不是常数
test_permission_broker.cc(122): error C2440: "return": 无法从 std::u8string 转换为 std::string
test_permission_broker.cc(453): error C2039: "thread": 不是 "_PROCESS_INFORMATION" 的成员
test_permission_broker.cc(510): error C2065: "_O_WRONLY": 未声明的标识符
test_permission_broker.cc(533): error C2664: 无法将参数 1 从 int 转换为 Conn
```

## 根因

用例的 Windows 分支按 MinGW 与 glibc 的写法编写，没有在 MSVC 下编译过：

- `INVALID_HANDLE_VALUE` 是含 `reinterpret_cast` 的表达式，MSVC 不接受它作为 `constexpr` 的初始化式。
- `std::filesystem::path::u8string()` 在 C++20 下返回 `std::u8string`，不能直接转换成 `std::string`。
- `PROCESS_INFORMATION` 的成员名是 `hProcess` 与 `hThread`，小写的 `process` 与 `thread` 是另一结构体的成员。
- `_O_WRONLY` 需要 `<fcntl.h>`，用例的 Windows 包含列表里没有它。
- 子进程向报告描述符写错误信息时调用了接收连接的 `WriteLine(Conn, std::string)`，而报告描述符是 C 运行时的整数文件
  描述符。

## 修复内容

- 两个无效句柄常量改为 `const` 初始化。
- `JoinPath` 在 Windows 上经宽字符路径拼接后转回 UTF-8，结果仍是 UTF-8。
- 进程与线程句柄改用 `hProcess` 与 `hThread`。
- Windows 的包含列表补上 `<fcntl.h>`。
- 新增 `WriteReportLine`，Windows 分支用 `_write` 写整数文件描述符，其他平台沿用 `WriteLine`。

## 复现测试用例

`tests/ut/permission_broker/test_permission_broker.cc`（修复前在 Windows 构建主机上无法编译）。

## 验收标准

该用例在三个平台上构建并通过。
