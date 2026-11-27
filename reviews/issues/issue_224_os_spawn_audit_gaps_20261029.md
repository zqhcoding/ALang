# Issue #224: [模块 os/跨平台] os.spawn 上游实现审计：write NUL 截断契约缺口、看护盲区（守卫已由审计方补齐）与 Windows 侧三处边角

- **分类**: 原生模块（os.spawn 管道原语）：能力缺口、测试维护与边角记录
- **风险**: 低-中（NUL 截断使二进制协议载荷不可写且静默丢失；其余为低危边角）
- **日期**: 2026-10-29（审计方验收会话对上游 `9f227e7d`/`66a2261b`/`cc64a0d0` 的专项审计）
- **状态**: resolved（2026-10-30 开发方处置：writeBytes(bytes) 重载双侧落地，resultStrLen 由 int 改为 size_t。NUL 文本契约按 write() 现状保留；Windows 行为项（hStdError NULL、drain 错误码、终止契约）维持记录，需 Windows 主机验证。另有附发现：codec.encode 同族 NUL 截断，另行跟踪，见文末当日节）
- **关联**: #12（NUL 字符串贯通先例）/ #63（Make* 所有权纪律审计）/ SPIKE-A5（spawn 测试）

## 1. write NUL 截断契约缺口（双侧同构，实测）

`OsSpawnWrite`（os_adapter.cc:1089）与 `OsSpawnWinWrite`（os_adapter_win.cc:154）均以
`strlen(data)` 定长。str 槽位本身可携带 NUL（#12 已贯通词法、比较与真值），但：

```
p.write("ab" + "\x00" + "cd\n")   # 实测子进程 readRaw(16) 只收到 len=2（"ab"）
```

内嵌 NUL 起的全部载荷被静默丢弃，也没有 writeBytes 对应物可绕开。二进制协议
（长度前缀帧内含 \x00）经 spawn 管道不可写。修复方向：strLen 贯通
（#12 同族站点）或新增 `writeBytes(bytes)` 重载（readBytes 已有先例）。

## 2. 看护盲区（本会话补齐，`tests/os/test_os_spawn_edges.al` 五形态）

原 `test_os_spawn_pipes.al` 覆盖 6 个正常路径形态；以下形态缺失，本会话已补齐：

| 形态 | 判据 | 备注 |
|---|---|---|
| write 对已退出子进程 | 必抛 OSError（EPIPE ↔ ERROR_BROKEN_PIPE/ERROR_NO_DATA 映射） | 双平台错误映射通道此前零覆盖 |
| argv 校验拒绝 | 空列表 / 非串元素 TypeError | |
| wait/exitCode 幂等 | 二次 wait 同码 + exited/exitCode 缓存 | |
| 超过管容的载荷 256KB | 强制阻塞写 worker+resume 路径 | 原"大载荷"形态 32KB 小于 POSIX 64KB 管容，POSIX 上从未真实阻塞，coro 阻塞写路径仅在 Windows 真实走到；本形态在双平台强制触发 |
| NUL 截断现状固定 | 子进程只收 len=2 | 固定现状的用例，第 1 项修复后需同步更新 |

补齐后的守卫在 macOS 上两轮全绿（fresh + cache）。

## 3. Windows 侧边角（静态审计，低危记录）

1. `OsAsyncContext.resultStrLen` 为 int，载荷 >2GB 时截断（现实中不可达，仅记录）。
2. `si.hStdError = GetStdHandle(STD_ERROR_HANDLE)`（os_adapter_win.cc:479）：分离/GUI
   宿主下为 NULL，子进程 stderr 无效（与 POSIX 侧 stderr 直通的语义存在缺口）。
3. `SpawnWinDrain`：`PeekNamedPipe` 失败时仅处理 ERROR_BROKEN_PIPE；其它错误码
   （如 ERROR_INVALID_HANDLE 竞态）不关句柄，后续 read 始终静默返回 ""（对照 POSIX
   drain 对 EAGAIN/EBUF 的处理）。
4. `CreateProcessW` 解析顺序（app dir/cwd/system32/PATH）与 execvp 的 PATH 语义存在
   差异，属平台常态，在文档加注说明。
5. finalize 对活动子进程调用 `TerminateProcess(1)`，与 POSIX 的 SIGTERM 不同，和 pty
   win finalize 属同一契约（记录）。

## 4. 非协程上下文阻塞写死锁形态（双侧同构，契约内）

`heapFrame == nullptr` 时 write 在调用线程 BeginNativeWait 阻塞：child 不读 stdin
且 parent 不 drain stdout 时会构成经典死锁（POSIX 侧同构）。建议 SPEC 的 spawn 章节记
载该约束（大载荷写入应在协程上下文或先起 drain）。

## 复现命令

```
output/bin/al tests/os/test_os_spawn_edges.al          # 五形态守卫（补齐后绿）
# NUL 截断最小复现：见 issue 内嵌 write/readRaw 片段
```

## 2026-10-30 开发方处置（writeBytes 已实现，resolved）

修复形态（采纳本单第 1 节列出的方向 2：bytes 重载，而非 strLen 贯通）：

- `OsSpawnWriteBytes`（POSIX）+ `OsSpawnWinWriteBytes`（Windows）：收
  `LANG_SLOT_BYTES`（`LangBytesBuffer.len` 原生携带长度，跨边界不截断），走与
  write() 完全相同的阻塞/协程 worker+EPIPE↔ERROR_BROKEN_PIPE 映射路径（共享
  `SpawnWritePayload`/`SpawnWinWritePayload`）；
- 协程上下文载荷由 strdup 改为 malloc+memcpy（NUL 安全）；`resultStrLen` 由 int 改为
  size_t（对应本单 3.1 项）；
- `write()` 维持文本契约（strVal 边界 strdup 截断），shape 5 的现状固定用例保留并注明；
  二进制协议载荷走 writeBytes（shape 6 新增：`b"ab\x00cd\n"` 6 字节 round-trip，
  子进程 readRaw 报 len=6）。

验证：os 类别 2 轮 11/11×2 全绿（--fresh）。

Windows 行为项维持记录（3.2 hStdError NULL、3.3 drain 错误码、3.5 终止契约，
以及第 4 节非协程阻塞写死锁形态的 SPEC 注记）：需 Windows 实机验证，随下次 Windows 同步批处理。

附发现（同族新问题，另行跟踪）：`codec.encode("ab\x00cd", "utf-8")` 返回 len=2。
codec 模块的 encode 同样以 strlen 定长，NUL 起载荷被静默丢弃（即本单第 1 项的同构站点
出现在 codec；#12 贯通了字符串本体，codec 的 UTF-8 编码路径未贯通）。
