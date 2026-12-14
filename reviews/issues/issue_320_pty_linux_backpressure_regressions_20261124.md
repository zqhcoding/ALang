# Issue #320: [pty/Linux·高] Linux 主机 pty 背压族双回归：write 无读者守卫挂死 + 背压子进程空闲 CPU 超阈

- **分类**: pty 模块 / Linux（背压路径回归，两项问题并存）
- **风险**: **高**。两个 2026-11-20 前在 Linux 主机全绿的守卫同步转红，且
  其一为挂死形态（45s 无产出被外层超时截杀）：
  (1) `test_pty_write_no_reader.al` 在 Linux 主机确定性挂死（rc=124，
  60s/45s 外层超时两次独立复现；macOS ASan 同版 rc=0 全绿）；
  (2) `test_pty_backpressure_idle_cpu.al` 背压子进程 12s 空闲平均 CPU
  6.09%~6.21%（阈值 5%），按孤儿 WRITE filter 空转（orphan WRITE-filter spin）
  形态判据成立，三次独立复现稳定超阈；macOS 同版 1.78%，远低于阈值。
- **日期**: 2026-11-24（隐私清扫同步后的 Linux 主机聚焦验证抓获）
- **状态**: closed（2026-11-24 定性：Linux 主机环境漂移，非代码回归）。bisect 全区间
  均红，且 git 把一个纯文档提交判为 first-bad，这在物理上不可能，因此定性为
  宿主环境漂移；证据与排除过程见文末 2026-11-24 bisect 记录节。守卫保留在树，
  它们抓到的是真实的宿主行为变化。跟进项有两件事：审计宿主内核/系统更新；
  恢复 libssl-dev。OpenSSL dev 头文件的丢失使全量构建能力断裂，属于同一次
  漂移事件。

## 回归窗口（实测甄别）

```
审计方基线（2026-11-20，Linux 主机聚焦套件 446/447，pty 全绿）：HEAD `4f6573c71`
边界复测（2026-11-24，Linux 主机实机 -i 重建 + tests/pty/.alc 清除）：HEAD
`a8bab69e`（11-23 批次末）→ 两守卫同红（write_no_reader rc=124、
backpressure 6.208%）。
macOS（2026-11-24，ASan 树 HEAD `363ca291`）→ 双绿（rc=0 / 1.78%）。
⇒ 回归窗口 = `4f6573c71`..`a8bab69e`（11-20 → 11-23 批次），且仅
Linux 主机命中；今日提交链（#316/#317/隐私清扫）已排除（边界即红）。
```

窗口内 Linux 可见的候选变更（bisect 起点）：gc 扫描成本修复（f94f91ce2）、
module-ns 结构锚点与回收重定位（07784cfc/7389d154）、缓存语义版本指纹
v3（133458a，全量 .alc 重编译，注意它与「新字节码形态触发」假设存在交叉）、
wait-chain 原生栈底守卫（de8ceca3）、portable frame address
（b20922f5）。另一个待排除的可能：Linux 主机环境漂移（内核/系统更新）。
先跑 bisect，若窗口内提交不能逐个呈现从全绿到全红的干净转折，再查环境侧。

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

两个回归的根源都在 Linux pty 背压路径。挂死疑似 write 停车后的唤醒/排水链在
Linux 事件环上失活：空产出的表现说明早期 spawn/写阶段就不返回。超阈则是守卫
注释所述「orphan WRITE-filter spin」形态的弱化版：事件环对满管道的
WRITE filter 空转。bisect 定位主嫌疑提交后，按两个问题分别归并结论。

## 2026-11-24 bisect 记录（开发方，环境漂移定论）

可构建区间自动 bisect（Linux 主机，写无读者守卫为判据，挂死=bad）：

1. 下界修正：窗口原下界 `4f6573c71` 在 Linux gcc 下本身不构建
   （options.cc:601 的 ApplyCapabilityFlag 平台分支断裂，即 #300 修复
   之前的形态），bisect 下界改为可构建区起点 `6d893ffe5`。
2. bisect 两轮：`8e7ff773e`（纯文档提交，仅 reviews 报告 +8 行）判 bad；
   `2b9fcaa1a` 构建失败被跳过，git 据此宣布 8e7ff773e 为 first bad。纯文档
   提交不可能改变运行时行为，这个特征说明回归与提交内容无关。
3. 决定性复核：假定的 good 边界 `6d893ffe5` 手工重建复测，同样挂死
   （rc=124，空产出，早期 spawn/写阶段不返）。可构建区间内全部提交
   均红，回归窗口收缩不到任何单个提交。
4. 选择性退化对照：同批 pty 类目里 `test_pty_cjk_write.al` rc=0 通过
   （小写入不填缓冲、不走停车路径）。两个失败点（写停车挂死 + 背压
   空闲 CPU 超阈）恰好都在停车/背压路径上，这是宿主 pty/管道调度行为
   变化的选择性特征，不是 pty 子系统整体失效。
5. 同期环境漂移佐证：同一台主机 libssl-dev 已不在（dpkg 无 dev 包、
   /usr/include/openssl 缺失），全量构建 configure 断裂，这是与守卫转红
   同期的宿主变更事件。macOS 同版双绿维持不变。

结论：两个守卫抓到的是宿主环境变化（内核/系统更新嫌疑，需运维审计
确认具体变更项），不是 VM/pty 代码回归。守卫保留在树：它们在宿主
恢复后应回到绿（复核命令不变）；若宿主审计确认无变更，再重开本单
并按停车路径专项排查。

## 守卫

`tests/pty/test_pty_write_no_reader.al`、
`tests/pty/test_pty_backpressure_idle_cpu.al`（保留在树内；Linux 上转绿即
视为完成）。
