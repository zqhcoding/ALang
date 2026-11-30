# Issue #354: [os/pty·高] 输出与参数的 NUL 截断家族（popen/spawn/pty/system/setEnv/argv）

- **分类**: os/pty 模块（数据保真）
- **风险**: 高（子进程输出含 NUL 时静默丢数据；命令/参数与环境值含 NUL 时执行被截断的形态）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。修复——参数侧：os 新增 `OsArgHasNul`/`OsRejectNul`，system/popen/popenBytes 命令、spawn argv 元素、setEnv 名值、unsetEnv 名、chDir/chmod 路径含 NUL 一律 ValueError（exec/环境/路径消费均为 C 字符串，截断即变形执行）。输出侧：popen/popenBytes 读取循环 fgets→fread 按长拼接；popenBytes 字节通道 MakeBytes 按长返回（NUL 保真）；popen 文本通道输出含 NUL 时 ValueError（MakeString 无法携带 NUL，拒绝优于静默截断），resume 路径同步归类；spawn.read 文本解码 NUL 拒绝（readBytes 本就按长保真）。pty 侧：read 直接路径 NUL 块 ValueError（指向 readBytes）；异步 worker 改按长拷贝、resume 判 NUL；wait() 排空输出改长度携带（context 增 drainedOutputLen），含 NUL 存 bytes 形态属性，read 拒绝不清理（readBytes 可恢复）、readBytes 增排空消费。A/B 复现：旧二进制 popenBytes 静默截断、popen 静默截断、system/setEnv/spawn 执行截断形态。守卫 `tests/os/test_os_nul_io.al`（字节保真正向 ×2、文本拒绝、参数拒绝 ×3）；os/io/pty+SPEC 焦点回归三模式轮绿。pty Windows 分支（pty_adapter_win.cc）同型 inspection 验证，随收尾实机跑全量）

## 现象

- `os.popen`/`popenBytes`：`fgets` + `std::string::operator+=(const char*)` 在首个 NUL 处停止（同步与协程两条路径同型），`printf 'a\0b'` 只得 "a"；`MakeString(output.c_str())` 再截一次。
- `os.spawn().read()/readBytes()`：读取循环按 NUL 截断后 `MakeString(c_str())`。
- `pty.read()`：`strdup(buf)` 直通，块内 NUL 后丢弃。
- 参数侧：`system` 命令串、`spawn` argv 元素、`setEnv` 名/值、`chDir`/`chmod` 路径按 c_str 消费，含 NUL 即截断执行（`os.system("echo a\0b")` 执行 `echo a`）。

## 影响

二进制管道数据（popenBytes 承诺原始字节）静默损坏；命令注入面变形（截断可能恰好绕过审查）。

## 修复方向

输出侧按长度消费（读取循环已有长度，改用长度拼接；MakeString 换 MakeBytes 或长度感知构造——后者属模块 API 能力，见票 #415 相关项）；参数侧统一拒绝含 NUL 的命令/argv/环境值（ValueError）。守卫：popenBytes/spawn.readBytes 的 NUL 保真负向与正向、system/setEnv NUL 拒绝。
