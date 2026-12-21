# Issue #484: [模块 API/低] 原生模块接口读列表不触发读取事件

- **分类**: 模块 API（`api->ListLen` / `api->ListGet`，`lang/c/vm/module_api.cc`）。
- **风险**: 低。原生模块读取已登记观察器的列表时，依赖追踪看不到这些读取；仓库内调用面是
  `fs.watch` 与 `fs.waitChange`（`modules/fs/fs_adapter.cc` 读取调用方传入的路径列表与 id 列表）。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_484_resolved.md`）。原状态记录：tofix（开发方发现并修复，待审计方验收）

## 现状（实测，2026-12-16）

模块 API 读取容器的入口共五个。三个迭代入口（`ListIter`/`DictIter`/`SetIter`）在迭代时逐元素触发
读取事件，`ApiListLen` 与 `ApiListGet` 不触发任何读取事件，与存储类型无关：

- `ApiListLen` 直接返回 `Len()`，不发事件；
- `ApiListGet` 在容器锁下取元素，不发事件，读出子容器时也不传播观察器。

对照 #457 的验收标准："读取观察器登记之后，任何结果依赖容器内容或长度的读取都触发读取事件，无论
该读取由虚拟机指令、容器方法还是内建函数完成"。原生模块接口的这两个入口属于同一类读取。

## 复现

`tests/native_module/test_api_probe_container_observe.al` 的读取一节（随修复提交）：对登记了读取
观察器的列表调用 `probe.listReadSum(r)`（内部依次 `ListLen` + 逐下标 `ListGet`），修复前事件数为
0，修复后为 `#len` 加每个下标各一个事件。`tests/native_module/api_probe_mod.cc` 增加了
`listReadSum` 与 `listGetAt` 两个探测函数，`bash tests/native_module/build.sh` 重新编译后运行。

## 修复

见 `reviews/issues/tofix_issue_484.md`。
