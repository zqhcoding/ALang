# tofix_issue_484 — 模块 API 的 ListLen 与 ListGet 触发读取事件

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_484_module_api_list_reads_unobserved_20261216.md`

## 根因

`ApiListLen` 与 `ApiListGet`（`lang/c/vm/module_api.cc`）直接读容器存储，没有检查容器的已追踪标志，
也没有调用读取通知。#457 补齐原生读取路径时覆盖了迭代入口与虚拟机内建实现，漏掉了这两个入口。

## 修复

- `ApiListLen`：已追踪列表在容器锁内发一个 `#len` 事件（`NotifyContainerLen`），然后返回长度。未追踪
  路径与原来完全一致。
- `ApiListGet`：已追踪列表先对下标发一个读取事件，再取元素。回调是用户代码，可能缩小列表，所以通知
  之后重新检查下标范围，越界返回 void。读出的元素是子容器时调用 `PropagateObserversToChild`，与解释器
  下标读取的交出行为一致。下标越界返回 void，不触发事件（没有读到元素）。未追踪路径与原来完全一致。
- `lang/api/lang_module.h` 是下游共用的 ABI 头，本次修复只改行为，不需要改它。

## 守卫与 SPEC

- `tests/native_module/api_probe_mod.cc` 增加 `listReadSum`（`ListLen` + 逐下标 `ListGet` 求和）与
  `listGetAt`（按下标 `ListGet`）。
- `tests/native_module/test_api_probe_container_observe.al` 增加读取一节：事件序列为 `#len` 与每个
  下标；越界原生读返回 void 且不发事件；原生读交出的子容器带观察器；经传播获得观察器的整数存储子
  列表被原生读时逐元素触发。
- `SPEC_zh.md` 与 `SPEC_en.md` 的读取事件表各加一行，写明这两个入口的事件语义。

## 验证记录（macOS arm64，2026-12-16）

- `bash tests/run.sh --test native_module/test_api_probe_container_observe.al`：四个模式轮全部通过。
- `bash tests/run.sh --only native_module,fs`：聚焦回归通过（fs.watch / fs.waitChange 走这两个入口，
  传入未追踪列表时行为不变）。
