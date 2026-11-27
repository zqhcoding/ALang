# Issue #289: [vm/gc] 弱容器包装对象提前释放：test_gc_weak_containers 在 ASan 构建确定性 use-after-poison（WeakWrapperDead 读已释放包装头）

- **分类**: 运行时（GC × 弱容器包装对象生命周期），内存安全
- **风险**: **高**。ASan 构建确定性崩溃（3/3）；release 构建下是静默读已释放内存
  （`weakData->referent` 悬垂指针），弱值字典与弱键字典的存活判定可能在真实工作负载
  下误判（has/get/len 的 prune 语义失真，最坏情况访问到已被重用槽位上的伪 weakData）。
  2026-11-11 审计方审计门禁在同测试上 ASan ×5 全部通过，这次回归出现在 2026-11-11..11-16 窗口内
  （嫌疑改动：collector 接缝重构、显式 collect 语义、gc 拆分，见下）。
- **日期**: 2026-11-16（审计轮的门禁检查中发现）
- **状态**: resolved（2026-11-16 开发方闭环）。修复提交：弱容器包装注册表
  （`WeakContainerData::wrapperFor`）改为为每个包装对象持有一个真实引用单位
  （插入时取 GcRef、清理时 erase+GcUnref、容器析构时统一释放），审计记录同步把该
  注册表计入。开发方探针实证的根因与审计方假设（collect 的 trial deletion 误判）不同：
  崩溃那一轮 **gc rounds: (none collected yet)，没有执行过任何 collect**，包装对象
  是经 rc 路径释放的（free 环里成批的 `path=rc` 记录）。释放点回溯固定到
  `WeakContainerPrune` 的死键收集向量析构：prune 释放内层容器条目后，
  `dead` 向量在作用域末尾析构，把包装对象的最后一个引用单位放掉（rc→0，slab 封毒），
  随后的 stale-map 清理循环再用裸借用解引用已释放的包装头。裸借用与 prune 自身的
  释放序列存在结构性冲突；map 承担持有引用之后，死检查的解引用始终安全。验收：
  `test_gc_weak_containers.al` 恢复通过，加上新守卫
  `test_gc_weak_wrapper_map_ownership.al`（修复前必然失败的精确崩溃序列）与
  `test_gc_weak_container_stress.al`（四形态 churn（反复创建并丢弃对象）× 显式 collect 压力）。

## 观测行为（实测，2026-11-16 本机 macOS arm64 ASan 构建，HEAD c381833c）

`output/bin/al tests/gc/test_gc_weak_containers.al` → rc=134，3/3 确定性：

```
==NNNN==ERROR: AddressSanitizer: use-after-poison on address 0x0001060bf7c0
READ of size 8 at 0x0001060bf7c0 thread T0
    #0 0x0001031e0914 in lang::vm::(anonymous namespace)::WeakWrapperDead(Object*)+0x40
       (output/bin/al:arm64+0x100350914)
```

符号核验（nm）：`WeakWrapperDead` @ 0x1003508d4，pc = 函数起始 +0x40，正好是
`w->weakData->referent.load()` 的 8 字节指针读。这说明 `w`（弱包装对象）已经进了 slab
封毒区：#190 修复后，ASan 构建的 carve 封毒无条件生效，free 路径会先封毒，读已
释放槽位立即触发 use-after-poison。套件聚焦轮里同类目其余测试都通过
（test_gc_weak_container_operators PASS、test_gc_weakref PASS），只有这一个测试触发。

## 影响

弱容器四形态（WeakValueDict/WeakKeyDict/WeakValueSet/WeakKeySet）的包装对象
存活判定会读已释放内存：prune/has/get/len 的死活判定依赖 `referent` 的读值，悬垂读
使判死或判活的结果未定义；并且包装对象的槽位被重用后，可以伪装成任意对象头。

## 根因方向（审计方）

窗口内的 gc 系列提交改变了自动 collect 的可达性语义：显式 root-marked cycle
collection（`1ab3ded0`，GcMarkRoots + 全部未标记对象进 trial deletion）、
candidate pin 标志（`448e27ec` 种子化）、collector 接缝重构（`961c7fb9`）与
gc 单体拆分（`d2f42a53`）。弱包装对象是 WeakMakeWrapper 的产物，被容器条目和
`wrapperFor` 注册表双重引用。如果它在某轮 trial deletion 中不被任何 GC 根锚定，
而 candidate pin 的判定又失误，它就会被整体释放（连 weakData 一起）；之后
容器操作仍按既有引用去读它的头。**嫌疑提交按嫌疑度排序**：`1ab3ded0` / `448e27ec` / `62b87c10`
（collect 语义）大于 `961c7fb9` / `d2f42a53`（拆分与接缝，声称零逻辑变更）。
修复方向：在 collect 的 candidate 判定中显式豁免 weakData 的持有者（wrapper），
或者由容器注册表把它锚定。回归验证范围：弱容器一族的全部测试，加上
显式 collect 与混合弱容器的新守卫。

## 复现命令

```bash
# ASan 构建（仓库当前 -A 状态）
output/bin/al tests/gc/test_gc_weak_containers.al    # rc=134, use-after-poison @ WeakWrapperDead+0x40（3/3）
# 对照：套件同族其余测试全绿
output/bin/al tests/gc/test_gc_weak_container_operators.al
output/bin/al tests/gc/test_gc_weakref.al
```

## 复现测试用例

- 现存守卫本身就是复现用例：`tests/gc/test_gc_weak_containers.al`（2026-11-11 在 ASan 下
  跑 5 轮都通过，现在确定性失败。修复验收 = 本测试恢复通过 + 弱容器一族 + 显式 collect 混合形态新守卫）。

## SPEC 引用

SPEC §15.5 弱容器（弱侧死亡语义：死条目消失、活条目解析出存活值。判死依赖
referent 的读值，读到已释放的包装对象会让语义无法定义）；§22.3 Slot/GC 引用计数。

## 源码证据

- `lang/c/vm/core/builtin/weak_container.cc:57` `WeakWrapperDead`
  （`w->weakData->referent.load(relaxed)` 无存活校验，10 个调用点全部直读）；
- 崩溃即调用点之一在容器条目遍历（WeakValueDict prune 路径）。
