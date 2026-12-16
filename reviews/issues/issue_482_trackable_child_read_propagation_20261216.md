# Issue #482: [语言运行时/高] 可追踪容器：子容器的读取观察器未随读取传播

- **分类**: 语言运行时（容器观察 / SPEC §12.4「子容器」节）。实现与 SPEC 矛盾，属缺陷。
- **风险**: 高。依赖读取传播的下游（AUI 响应式状态原语的依赖追踪：界面函数读取
  `state["items"][0]` 时，深层读取无法登记依赖，嵌套状态的界面更新静默失效）。
  写侧传播正常，读侧缺失，行为不对称。
- **日期**: 2026-12-16
- **状态**: open

## 症状

从已登记观察器的容器中读出子容器后（`child = d["items"]`），SPEC §12.4「子容器」
节要求"子容器获得同样的观察器"。实测：子容器的**写入**事件照常触发，子容器的
**读取**事件完全不触发——child 上的元素读取不产生任何读取事件，依赖追踪因此
拿不到深层读取记录。

预期 vs 实测（最小复现，见 `tests/SPEC/12_set/4_trackable/test_observe_child_read_propagation_spec.al`）：

```al
d = {"items": [1, 2]}
events = []
d.observeRead(function(c, k) { events.append("root-read " + str(k)) })
d.observeWrite(function(c, op, k, v, old) { events.append("root-write " + op + " " + str(k)) })

child = d["items"]     # 读取传播：child 获得同样的观察器
x = child[0]           # 预期触发 child 的读取事件（container=child, key=0）
child[0] = 9           # 预期触发 child 的写入事件
```

- 实测：`events == ["root-read items", "root-write set 0"]`（child 读取事件缺失；
  child 写入事件正常，且 container 参数为 child 本身）。
- 预期：`events == ["root-read items", "child-read 0", "root-write set 0"]`。

补充事实：

1. 手动给 child 登记观察器后，child 的读取事件正常触发（说明事件分发路径本身
   没有问题，缺失的是 hand-out 时的观察器传播）。
2. 连续两次 `d["items"]` 返回同一对象（`id()` 相等），不是每次包装新代理导致的
   观察器丢失。
3. JIT 路径未单独验证；解释器路径已稳定复现。

## 环境上下文

- 复现命令：`al tests/SPEC/12_set/4_trackable/test_observe_child_read_propagation_spec.al`
  （部署二进制 `output/bin/al`，解释器执行，无 JIT 形态）。
- 现状断言输出：`AssertionError: expected three events, got [root-read items, root-write set 0]`。

## 初步根因分析

`d["items"]` 的读取路径触发了根容器的读取事件，但没有执行"给返回的子容器登记
同样观察器"的传播步骤。写入路径存在等价传播（对子容器的写入能触发事件），推测
写入侧在事件分派前有独立的子容器定位/观察器检查，而读取侧只对"事件所属容器"
分派、未对返回值做传播。修复方向：读取事件的分派处（或子容器返回处）按写入侧
同型的传播逻辑给子容器登记当前观察器；注意与「切片等产生新容器的操作，新容器
不带观察器」的规则保持边界清晰——传播只针对返回**同一存储**的子容器，不针对
拷贝产生的新容器。

## 复现用例

已随本单提交：`tests/SPEC/12_set/4_trackable/test_observe_child_read_propagation_spec.al`
（自包含，仅内建容器观察，无第三方模块；断言失败即复现）。
