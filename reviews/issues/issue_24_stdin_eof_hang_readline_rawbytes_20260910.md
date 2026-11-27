# Issue #24: 上游 readRaw/readLine 的 stdin EOF 挂起与含原始字节行的解码错位（macOS 复现）

- **分类**：VM stdin 输入路径（readRaw EOF 语义 / readLine 行装配）
- **风险等级**：高（4 个测试进程挂起至超时）/ 中（readLine 解码错位）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_24_resolved.md）
- **发现阶段**：阶段 3 修复会话基线确认时发现，不在 #9–#15 范围内，按先立单再修复的纪律处理。

## 现象（本机 macOS arm64 / Apple M4，3 次复跑一致）

上游提交 `0aa4f3d`（deterministic invalid-UTF-8 codepoint semantics）+ `2addb80` + `1a23b5d` 引入的 6 个 io 测试，在 macOS 本机：

| 测试 | 结果 | 形状 |
|---|---|---|
| tests/io/test_readraw_cjk_roundtrip.al | **TIMEOUT(124)** | 输入 4 字节（E4 BD A0 68），读完后期望第 5 次 `readRaw(1)` 返 void，进程挂起 |
| tests/io/test_readraw_invalid_ord_stable.al | **TIMEOUT(124)** | 同形状 |
| tests/io/test_readraw_multibyte_stream.al | **TIMEOUT(124)** | 同形状 |
| tests/io/test_readraw_n_gt_1.al | **TIMEOUT(124)** | 正确输出全部打印完后仍不退出（EOF 停车） |
| tests/io/test_readline_invalid_utf8.al | **FAIL(rc=1)** | `len=4, eq=false`。`"A" + E4 BD A0 + "B"` 的行码位视图应为 3（A/你/B），实测 4 |
| tests/io/test_readraw_feedinput_path.al | PASS | feedInput 队列路径不受影响 |

上游提交信息声称该组测试在作者环境为绿（"Suite: 717/722"）。差异指向平台事件循环语义，见根因。

## 复现测试用例

- 上游已提交入库的 6 个守卫即复现用例（tests/io/test_readraw_*.al + .input/.expected、test_readline_invalid_utf8.al）。
- 手动复现：`timeout 35 ./output/bin/al tests/io/test_readraw_cjk_roundtrip.al < tests/io/test_readraw_cjk_roundtrip.al.input` → rc=124。

## 根因定位（形状级）

1. **EOF 挂起**：`vm.cc:8649-8678`。协程上下文里 `WatchFd(STDIN_FILENO)` 成功即注册事件等待；`fstat(S_ISREG)` 的同步读回退仅在 WatchFd 失败时进入（`#ifndef _WIN32` 块，vm.cc:8657-8677）。Linux epoll 对常规文件必失败，于是走同步回退，EOF 正确返 void。macOS kqueue 对常规文件 WatchFd 成功，于是走事件路径，而该路径无 EOF 感知，输入耗尽后协程永久停车（`stdinBlockedCoros_` 等待永不触发的事件）。这与平台事件循环语义吻合，解释了作者环境（Linux？）绿、本机挂的现象。
2. **readLine 错位**：`0aa4f3d` 自述 `CharLen / CodepointToByteIndex / ByteToCodepointIndex` 曾 lead-based 无校验步进导致 `s[i]` 切片与 `len()` 失同步。readLine 的换行剥离/行装配路径（vm.cc:10926 附近注释所述 fragment 机制）对含原始字节行仍产生码位视图错位（len 4 vs 3，多出的 1 疑似 `\n` 未被剥离或某字节被双计）。

## SPEC 引用

- `0aa4f3d` 同步的 SPEC 字符串节：raw-byte 码位语义（每字节恰好一个码位，invalid 报 U+FFFD）、readRaw 无丢失契约、readLine 对 invalid 字节行为。

## 危害

- 任何 macOS/Windows 用户以管道/文件重定向喂 `readRaw` 的程序在输入耗尽后静默挂死（无超时、无诊断）。
- readLine 对含非法 UTF-8 字节的行产生错误内容。TUI/REPL 场景（freeloop）会直接命中。

## 修复方案建议（供开发方参考）

1. EOF 感知不依赖 WatchFd 是否成功：`WatchFd` 前后无条件 `fstat`，判定为常规文件/管道可同步读的形态时直接经同步路径处理；或在事件回调里对 `ReadByte()==-1`（EOF）唤醒停车协程并返 void。需覆盖 kqueue（macOS）/epoll（Linux）/SelectTracker（Windows）三后端行为矩阵。
2. readLine 行装配的换行剥离按**字节**判定（末字节 `'\n'`）而非码位步进视图，行内容码位视图复用 `ValidSeqLenAt` 统一规则。
3. 验收：6 个上游 io 测试在本机全绿；`test_stdin*`/feedInput 系列无回归。

## 关联

- 上游 `0aa4f3d` / `2addb80` / `1a23b5d`
- 与 issue #9（Unicode 词法）无根因交集（本单是 VM 输入路径），但同属 UTF-8 主题。先例代码 `ValidSeqLenAt`（gc.h）将被 #9 的词法解码原语归并复用（移至 lang/common/ 单一实现）。
