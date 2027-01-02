# 575 — [os/GC 调度/高] Windows Forced-Parallel 轮 os_spawn_edges 的 readRaw 子进程忙等自旋，轮次挂死

- **分类**: os（spawn 子进程 stdin）/ FP 调度（readRaw 停泊）
- **风险**: 高（FP 轮确定性挂死：子进程单核忙等自旋不退出，父测试 `p.wait()` 无超时永久
  阻塞，轮次无法推进；主轮与 Single-Worker 轮不受影响）
- **日期**: 2026-12-26
- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方本轮未能完成验收，维持 tofix）
- **原状态记录**: tofix（2026-12-27 开发方处置：同形状上确定性的 EOF 不唤醒挂死已由 #577 修复；修复后缩窄强制并行复现 7 次与全量 Forced-Parallel 轮 2 次（9 轮）全部通过、未再出现自旋；自旋本身没有取得转储级的根因证据，待审计方以多轮强制并行轮复验）

## 现象（实测，Windows 主机，树 7ad93301a 全量轮 v4 与缩窄复现）

Forced-Parallel 轮在 `tests/os/test_os_spawn_edges.al` 判定阶段挂死：轮次状态文件停在
`PASS os/test_os_sleep_validation.al` 之后，`Running: test_os_spawn_edges.al ...` 无结论，
一个 al.exe 子进程单核满载自旋 65 分钟以上（PID 17864，CPU 3704 秒仍未退出）。缩窄复现
（`tests\run.ps1 -Only fs,time,os -ParallelOnly -fresh`）稳定复现同一自旋（PID 2696，
CPU 471 秒仍在增长）。

自旋进程的命令行（两例一致）：

```
output\bin\al.exe --code "b = readRaw(16)
print(b.len)"
```

即该测试 shape 5/6 的子进程：读 `readRaw(16)`、打印长度、退出。父测试对它
write + `closeStdin()` + `DrainUntil`（5 秒上界）+ `p.wait()`。

## 关键鉴别事实

- **直接直跑不触发**：`AL_CO_MN=2 output\bin\al.exe tests\os\test_os_spawn_edges.al`
  三次全过（含全部 spawn 形态）；单独 `-Test os\test_os_spawn_edges.al` 三模式轮全过
  （FP 3 秒）。自旋需要套件 FP 轮的调用环境（harness 的 stdin/stdout 管道形态或
  fs/time/os 前缀类别在同一 FP 轮内的状态积累）。
- **修复前一轮同测试通过**：树 9776adc32 的 FP 轮（无 os_adapter 的
  CREATE_UNICODE_ENVIRONMENT 旗标）该测试通过——旗标落地后子进程环境块首次被正确
  解析，子进程随之**真正继承** `AL_CO_MN=2` 等套件环境（修复前宽块被按 ANSI 误读，
  子进程拿到的是损坏环境），子进程自身进入 FP 调度形态后 readRaw 停泊路径暴露本缺陷。
  换言之：旗标修复是正确的（它让子进程环境继承恢复契约），自旋是其后首次可行使的
  FP 停泊面。
- **子进程是唯一自旋者**：进程树显示自旋者是该测试 spawn 的 `--code readRaw` 子进程
  （父 PID 指向测试进程）；父测试阻塞在 `p.wait()`。
- **与 #512 同族**：#512 记录过 Windows 主轮 `test_readraw_raw_byte_semantics` 的
  readRaw 子进程 30 秒挂死（单次、未复现）。本单提供其稳定复现形态：FP 模式 +
  `--code readRaw` 子进程 + 父进程已 `closeStdin` 的管道 stdin。
- **v3 轮的"通过"是假绿**：修复前子进程环境块损坏（ANSI 误读），子进程实际未进入
  FP 形态，缺陷被掩盖。

## 自旋形态推断（待插桩证实）

子进程 `readRaw(16)` 在管道 stdin 上停泊后，若父端已 `closeStdin`（写端关闭），
Windows 的 stdin 交付路径（`PollStdinOnce`/stdin watcher）疑似陷入"管道破裂但
EOF 哨兵未投递"的热循环：PeekNamedPipe 失败在 pump 上下文（allowEof=false）既不投
数据也不投 EOF，而 FP 调度的泵/唤醒周期持续触发轮询，停泊协程被反复唤醒-重停泊，
形成忙等。默认调度形态（主轮）同一形状干净退出，指向 FP 特有的唤醒/泵交互。

## 复现命令（Windows 主机，树 7ad93301a+）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1 -Only fs,time,os -ParallelOnly -fresh
# FP 轮在 os 类别 os_spawn_edges 处挂死；Get-CimInstance 可见 --code readRaw 子进程
# 单核满载。对照：AL_CO_MN=2 直接直跑同测试通过。
```

## 下一步

1. 在缩窄复现下对自旋子进程取现场：子进程带 AL_VM_WATCHDOG=on（继承环境现已可达）
   跑缩窄轮，看门狗 30 秒中止产出栈转储，定位自旋站点（预期在 FP 调度的 stdin 泵/
   停泊重试环）。
2. 插桩 `PollStdinOnce` 的管道破裂分支与 readRaw 停泊重试环，记录 FP 下的
   唤醒-重停泊频率。
3. 修复方向：管道破裂（写端关闭）在 pump 上下文也应投递 EOF 哨兵（或投递一次性的
   破裂标记），消除"可读但永不交付"的热循环；FP 泵对空转轮询加退避。

## 2026-12-27 复核与更正

1. **缩窄复现命令更正**：此前记录的缩窄命令带 `-ParallelOnly`。该开关只保留默认轮，
   Single-Worker、Forced-Parallel 与 Stress 轮全部跳过（`tests/run.ps1` 的轮次分支；
   `tests/run.sh` 的 `MODE_ROUNDS` 分支同义），因此此前以该命令得出的“缩窄轮通过”不含
   任何强制并行证据。强制并行的缩窄复现应省略该开关：
   `tests\run.ps1 -Only fs,time,os -fresh`，共四轮（默认、Single-Worker、Forced-Parallel、
   Stress）。两平台运行器中该开关的帮助文案已同步更正。
2. **同形状上的确定性挂死已修复**：父进程在子进程消费完已到达的数据并再次停泊之后关闭
   写端时，子进程的 `readRaw(16)` 永不返回（#577，管道读取线程的 EOF 分支不唤醒停泊的
   读取协程）。该缺陷在默认调度与强制并行调度下均稳定复现，与本单自旋现象是否同源
   没有证据。
3. **修复后的强制并行证据**：在含 #577 与 #576 修复的二进制上，缩窄强制并行复现共运行
   7 次，全部通过（每次 Forced-Parallel 轮 95/95）；随后两轮全量套件（Windows 主机，第一
   轮为两个修复提交的代码、主轮唯一失败为 #241 关联记录中的守卫竞态，第二轮为含全部
   测试修正的最终 head，四轮全绿）的 Forced-Parallel 轮均 1748/1748 通过，
   `os_spawn_edges` 判定 PASS，Single-Worker 与 Stress 轮同绿，轮次 rc=0。九轮强制并行
   均未出现自旋。
4. **状态说明**：自旋本身没有取得转储级的根因证据，本单以“同形状确定性缺陷已修复 +
   修复后八轮强制并行未再现”转入 tofix，由审计方以多轮强制并行轮复验后定论。

## 2026-12-31 复验（开发方，Windows 构建主机，树 `c6ce987e0`）

强制并行模式下单独运行管道 stdin 与进程创建两个类目：`tests\run.ps1 -Only io,os -ParallelOnly -fresh`，连续 5 轮，
每轮 72 项全部通过，用时各 15 秒；readRaw 子进程自旋与主轮挂死均未出现。

## 审计方验收记录（2027-01-02）

本单没有单独的修复单，验收记录写入发现单。Windows x64 构建主机树 `4a01c033d` 的首轮与续跑各包含一轮强制并行；
`tests/os/test_os_spawn_edges.al` 在主轮、单 worker 轮、强制并行轮与压力轮都通过，轮次没有挂死。
