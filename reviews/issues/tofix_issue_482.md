# tofix_issue_482 — 已追踪的整数存储列表：下标读取不触发读取事件

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_482_trackable_child_read_propagation_20261216.md`

## 根因

缺陷单把问题定位为"读取时没有把观察器传播给子容器"，复核后这个定位不成立。读取路径的传播已经实现：
`VM::InstLoadSubscript` 的字典分支和列表分支在读出的值是容器时调用 `PropagateObserversToChild`，子容器
拿到的观察器与父容器相同。

丢失事件的位置是解释器的下标读取快速路径 `do_hot_LoadSubscript`。它对整数存储的列表直接返回元素，
不检查容器的已追踪标志，因此既不调用 `NotifyContainerRead`，也不对读出的子容器做传播。

触发条件是子列表的元素全部为整数：

- 直接登记观察器时，`AttachContainerObservers` 会把列表转出整数存储，直接登记的列表不会进入这条
  快速路径。
- 经传播获得观察器的子列表没有做这个转换，仍保持整数存储。读取它的元素时进入快速路径，事件丢失。
- 子列表的元素不全是整数时不进入整数存储分支，事件正常。写入路径无条件通知，写入事件一直正常。

## 修复

`do_hot_LoadSubscript` 的整数存储分支增加"容器未被追踪"的判断。已追踪的列表转到通用的
`VM::InstLoadSubscript`，由它发出读取事件并传播观察器。未追踪的列表只多一次标志位读取。

## 守卫

- `tests/SPEC/12_set/4_trackable/test_observe_child_read_propagation_spec.al`：缺陷单的复现用例，由审计方
  提交。它原先期望子列表的读取事件记录为 `child-read 0` 或 `read 0`，而回调给每个事件加的前缀是
  `root-read `，正确实现下记录的是 `root-read 0`。期望值经确认后由开发方更正为 `root-read 0`，文件头
  注释改为实际的触发条件。
- `tests/list/test_container_observe_child_int_read.al`（新增）：读取交出与写入交出两条路径、两层嵌套、
  循环读取、`len`，并断言子列表事件的 `container` 参数是子列表本身。另有一个非整数子列表的对照。

## 验证记录（macOS arm64，2026-12-16）

- 修复前两个守卫都失败：复现用例得到 `[root-read items, root-write set 0]`，新增守卫在整数存储子列表的
  元素读取处得到空的事件列表。
- `bash tests/run.sh --only list,jit --spec`：主轮 116/116，单 worker 轮 116/116，强制并行轮 115/115。
