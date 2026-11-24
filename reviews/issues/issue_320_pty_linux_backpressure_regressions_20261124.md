# Issue #320 — [pty/Linux·高] Linux 主机 pty 背压族双回归：write 无读者守卫挂死 + 背压子进程空闲 CPU 超阈

- **分类**: pty 模块 / Linux（背压路径回归，双面孔）
- **风险**: **高**——两个 2026-11-20 前在 Linux 主机全绿的守卫同步转红，且
  其一为挂死形态（45s 无产出被外层超时截杀）：
  (1) `test_pty_write_no_reader.al` 在 Linux 主机确定性挂死（rc=124，
  60s/45s 外层超时两次独立复现；macOS ASan 同版 rc=0 全绿）；
  (2) `test_pty_backpressure_idle_cpu.al` 背压子进程 12s 空闲平均 CPU
  6.09%~6.21%（阈值 5%，orphan WRITE-filter spin 形态判据），三次独立
  复现稳定超阈；macOS 同版 1.78% 远低于阈。
- **日期**: 2026-11-24（隐私清扫同步后的 Linux 主机聚焦门禁抓获）
- **状态**: open（红方立案；回归窗口已定位，bisect 待排期）

## 回归窗口（实测甄别）

```
蓝军基线（2026-11-20，Linux 主机聚焦套件 446/447，pty 全绿）：HEAD `4f6573c71`
边界复测（2026-11-24，Linux 主机实机 -i 重建 + tests/pty/.alc 清除）：HEAD
`a8bab69e`（11-23 批次末）→ 两守卫同红（write_no_reader rc=124、
backpressure 6.208%）。
macOS（2026-11-24，ASan 树 HEAD `363ca291`）→ 双绿（rc=0 / 1.78%）。
⇒ 回归窗口 = `4f6573c71`..`a8bab69e`（11-20 → 11-23 批次），且仅
Linux 主机命中；今日提交链（#316/#317/隐私清扫）已排除（边界即红）。
```

窗口内 Linux 可见的候选变更（bisect 起点）：gc 扫描成本修复（f94f91ce2）、
module-ns 结构锚点与回收重定位（07784cfc/7389d154）、缓存语义版本指纹
v3（133458a，全量 .alc 重编译——注意与「新字节码形态触发」假设交叉）、
wait-chain 原生栈底守卫（de8ceca3）、portable frame address
（b20922f5）。另一待排除面：Linux 主机环境漂移（内核/系统更新）——先跑
bisect，若窗口内逐步全绿转红不干净再查环境面。

## 复现命令

```bash
# Linux 主机，<checkout> 为仓根（pty 类目，--fresh）：
cd <checkout>
bash tests/run.sh --fresh --only pty
# 或单测直跑：
output/bin/al tests/pty/test_pty_write_no_reader.al          # 挂死（rc=124 @60s）
output/bin/al tests/pty/test_pty_backpressure_idle_cpu.al    # 6.1%~6.2% > 5%
# 对照：macOS ASan 同版双绿（rc=0 / 1.78%）
```

## 根因方向

两面孔同属 Linux pty 背压路径：挂死面疑似 write 停车后的唤醒/排水链在
Linux 事件环上失活（空产出 = 早期 spawn/写阶段即不返）；超阈面即守卫
注释所述「orphan WRITE-filter spin」形态的弱化版（事件环对满管道的
WRITE filter 空转）。bisect 定位主嫌疑提交后按面归并。

## 守卫

`tests/pty/test_pty_write_no_reader.al`、
`tests/pty/test_pty_backpressure_idle_cpu.al`（在树内；Linux 转绿即
闭环）。
