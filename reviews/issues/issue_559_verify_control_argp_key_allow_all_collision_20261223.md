# issue 559：verify-control 的 argp 数值键 65 与单字符 'A'（allow-all）在 kCapabilityKeys 前置循环冲突，控制通道在 argp 平台静默失效

- 日期: 2026-12-23
- 状态: resolved（2026-12-30 审计方验收通过）
- 原状态记录: tofix（2026-12-23 开发方修复已落库，等待审计方验收）
- 分类: cli / 验证控制通道
- 风险: 高（Linux 等 argp 平台上 `--verify-control` 被静默吞掉并误当 `--allow-all=值` 处理，控制服务器永不启动，确定性验证运行（虚拟时钟/时间推进）无限等待，`al verify` 相关测试全部悬挂）

## 观察到的行为

Linux 主机（Deepin 23.1，gcc 12.3.0，glibc argp）运行确定性时钟守卫：
`al verify --verify-epoch-ms=1000000 --control=stdio verify_time_child.al`，子进程
写完 `.ready` 后永久停在 `time.sleep(5)` 的虚拟等待上；看门狗硬超时转储显示主协程
`WAITING, blocked in native module`（虚拟时钟条件变量），事件环为空，进程内
不存在控制服务器线程（strace 全量跟踪：无任何 `read(0)`，命令行送入的
advanceTime 命令无人读取）。`[VC-DBG]` 临时诊断确认 `verifyMode=1` 而
`verifyControl=''`——`--verify-control=stdio` 被解析器静默丢弃。

同一命令在 macOS（手写解析器，按字符串名分发）正常工作，缺陷只影响 argp 平台。

## 影响

`al verify` 的确定性控制通道（虚拟时钟推进、单执行器泵、随机种子）在 argp 平台
整体不可用；`tests/time/test_time_virtual_clock.al` 与
`tests/cli/test_cli_verify_deterministic.al` 在 Linux 上悬挂直至套件预算超时。

## 根因

`lang/cli/options.cc` 的 argp 解析回调先用 `kCapabilityKeys` 表按数值键分发能力
旗标，再进入 switch。`--verify-control` 在选项表中的数值键为 65，与单字符键
`'A'`（ASCII 65，`-A`/allow-all）数值相同：argp 把 `--verify-control=stdio`
以 key=65 递给回调后，前置循环把它当作 `--allow-all=stdio` 吞掉并静默返回，
switch 的 `case 65` 永远不会执行（strace + 诊断证实）。此前 #556 只修了
`case 66:` 与 `case 'B'` 的 switch 重复值；该前置循环对同值的拦截在两个修复中
均被遗漏。

## 修复

`verify-control` 的数值键从 65 改为 78（选项表与 switch 分支同步）；核对
kCapabilityKeys 的全部字符键（`'A'` = 65）与其余数值键（61-77）不再有新冲突。

## 复现测试用例

`tests/time/test_time_virtual_clock.al` 与 `tests/cli/test_cli_verify_deterministic.al`
即为守卫：修复前两者在 Linux 上悬挂至套件预算超时（红），修复后通过（绿）；
macOS 行为不变。
