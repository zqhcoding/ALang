# 447 — Linux 宿主 pty 写停放路径自旋/挂起（backpressure_idle_cpu 与 write_no_reader）

分类为 pty 原生模块（Linux 写路径）。风险为中。2026-12-08 登记，状态为 tofix，待开发方定位修复、审计方验收。

## 观测行为（实测）

Linux 主机（Deepin 23，GCC 12.3，Release LTO）最终全量套件两个 pty 写类守卫失败：

- `tests/pty/test_pty_backpressure_idle_cpu.al`：主轮/单工轮/强制并行轮三轮均失败。直跑断言
  `assert(avg <= cpuMax, "backpressured child averaged ...% CPU ... orphan WRITE-filter spin shape")`
  触发（测试第 105 行）——被背压阻塞的子进程在空闲期 CPU 占用超标，呈写入过滤器自旋形态。
- `tests/pty/test_pty_write_no_reader.al`：套件内超时判失败；直跑超过 10 分钟不收敛（停放中的
  write 既不报错也不返回），同机 suite 轮次判定失败。

同一提交在 macOS（arm64）上两个测试均 PASS（write_no_reader 全部断言通过，约 2s 收敛；
backpressure 空闲 CPU 均值在阈值内）。判定为 Linux 独有的写停放路径缺陷。

## 影响面

Linux 上 pty.write 遇到无读者的停放场景会自旋吃满 CPU 或永久挂起，长驻终端类应用
（TIDE/FA 事件循环的 pty 面板）在 Linux 宿主上直接受影响。

## 根因方向

Linux 写停放路径的过滤器注册/唤醒逻辑：`modules/pty/pty_adapter.cc` 的 write 分支与
`blocking_common` 的就绪轮询在 Linux epoll 实现下的行为差异。测试断言文本自身即指向
"orphan WRITE-filter spin shape"——写入过滤器在无读者时被重复唤醒/未正确注销。建议对照
macOS kqueue 分支逐行核对 fd 注册与一次性唤醒语义。

## 复现命令

```sh
timeout 120 output/bin/al tests/pty/test_pty_backpressure_idle_cpu.al   # Linux 上断言 CPU 自旋
timeout 120 output/bin/al tests/pty/test_pty_write_no_reader.al         # Linux 上不收敛（macOS 2s 收敛）
```

## 验收

两测试在 Linux 主机转绿（自旋均值回落阈值内、停放写按超时契约收敛），macOS 无回归。
