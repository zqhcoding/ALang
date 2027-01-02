# 512 — [VM io/中] Windows 主轮单次出现的 piped-stdin 用例 30s 挂死（空输出、超时击杀），定向复现 52 次未再现

- **类别**: 运行时 stdin 送达（Windows 管道 stdin）
- **风险**: 中（主轮一次性失败；机制未定位，无法排除再次出现）
- **日期**: 2026-12-17
- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方本轮未能完成验收，维持 tofix）
- **原状态记录**: tofix（2026-12-28 开发方处置：同形态上确定性的 EOF 不唤醒挂死已由 #577 修复；修复后 Windows 两轮全量套件（含全部管道 stdin 用例与 FP 轮）全部通过，本单记录的单次挂死未再现；按同源推断转待验收，由审计方复验定论）

## 实测行为

Windows 全量套件 2026-12-17 基线轮（win_suite3.log）中 `io/test_readraw_raw_byte_semantics.al`
仅主轮失败：verdict 状态文件记录 `FAIL io/test_readraw_raw_byte_semantics.al 30`（恰为 30s 类目
超时），套件日志的输出段为空（`--- output ---` 后无任何字节，无 [CRASH] 标记）——子进程 30 秒
内没有产生任何输出，被 `Invoke-Alang` 超时击杀。同一轮的 Single-Worker/Forced-Parallel 两轮同
用例 PASS（0s）。该用例从 `.al.input`（4 字节：e4 bd a0 68）读 4 次 `readRaw(1)` 后打印；
空输出意味着子进程在第一次打印之前就停住。

## 已排除与复现尝试（全部未再现）

- 定向复现 52 次（Windows 主机）：
  - 12 次 stdin 从文件重定向、每轮删除 tests/io/.alc（模拟主轮新鲜编译）；
  - 20 次 `Invoke-Alang` 完全同形的管道 stdin/stdout/stderr（ProcessStartInfo + 4 字节写 + 关闭）；
  - 20 次同形 + 8 个 CPU 饱和 job 负载 + AL_LOG debug 文件落盘。
  全部 hang=0。
- 已排除脚手架字节问题：`Invoke-Alang` 用 `ReadAllBytes` 原样写字节（GBK 文本解码的坑已有
  注释防回归），`readRaw` 的单字节契约有独立用例覆盖。
- 子进程侧 `readRaw` 停泊路径的锁序（`stdinMutex_` 内先回灌部分进度再登记等待者）静态检查
  未发现丢失唤醒窗口；管道字节由专用 reader 线程阻塞 ReadFile 送进 `inputQueue_` 并
  PostCallback 唤醒，两条唤醒路径（推入前/后）在锁序下都有覆盖。

## 根因方向

未定位。单次现象 + 主轮专属（负载/长时间运行的 PowerShell 父进程/特定内存压力）提示低概率
调度窗口。两个候选方向：

1. Windows 管道 stdin 的 reader 线程与 `readRaw` 停泊登记之间在极端调度下仍有未覆盖的交错
   （需要复现时的 AL_LOG 全量踪迹才能判定）。
2. 事件循环 Windows 后端的唤醒/单次泵语义（与 #508 修的面相邻）：#508 修复改变了空队列唤醒
   不再终止单次泵的行为，主轮重跑可观察该失败是否随 #508 一并消失。

## 下一步

1. 随下一轮 Windows 全量套件观察是否复现（#508 修复已合入待验证的工作树）。
2. 若再现：立即保留 `AL_LOG_FILE` 踪迹（进程被击杀后文件落盘），按踪迹定位停泊点。
3. 若不再现：保持 open 两轮后降级为低风险观察项。

## 复现命令

无法定向复现（见上）。观察入口：

```
# Windows 主机全量套件主轮
powershell -File tests\run.ps1
# 关注 io/test_readraw_raw_byte_semantics.al 的主轮 verdict 与输出段
```

## 关联记录（2026-12-27）

#577 在同一类形状（Windows 管道 stdin 上的 readRaw 子进程）上确定了可稳定复现的挂死机制：
管道读取线程的 EOF 分支不唤醒已停泊的读取协程，子进程在父进程延迟关闭写端后永久停泊。
本单记录的主轮单次挂死是否同源没有证据，本单保持 open。

## 2026-12-28 状态刷新

#577 确定了同一形状（Windows 管道 stdin 上的 readRaw 子进程）可稳定复现的挂死机制并已
修复：管道读取线程的 EOF 分支不唤醒已停泊的读取协程。修复后（2026-12-27/28）Windows
主机两轮全量套件四轮全绿（主轮含全部 io 用例、Forced-Parallel 轮 1748/1748 ×2），本单
记录的主轮单次挂死未再现。本单没有独立复现手段（52 次定向复现均未再现），按“同源
推断 + 修复后多轮全绿”转入 tofix，由审计方复验定论；若复现，与 #577 的机制对照将直接
给出证据。

## 2026-12-31 复验（开发方，Windows 构建主机，树 `c6ce987e0`）

强制并行模式下单独运行管道 stdin 与进程创建两个类目：`tests\run.ps1 -Only io,os -ParallelOnly -fresh`，连续 5 轮，
每轮 72 项全部通过，用时各 15 秒；readRaw 子进程自旋与主轮挂死均未出现。

## 审计方验收记录（2027-01-02）

本单没有单独的修复单，验收记录写入发现单。Windows x64 构建主机树 `4a01c033d` 的首轮与续跑各包含一轮强制并行；`io` 与 `os`
类目在主轮、单 worker 轮、强制并行轮与压力轮全部通过，30 秒挂死没有再现。
