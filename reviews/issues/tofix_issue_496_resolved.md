# tofix_issue_496 — 原生模块接口的迭代入口向交出的子容器传播观察器，GetAttr 读字典条目触发读取事件

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_496_module_api_iter_handout_unobserved_20261217.md`

## 根因

#485 新增的 `VM::NotifyContainerElementRead` 只替换了虚拟机内建的读取路径。模块 API 的三个迭代入口和
`GetAttr` 的字典分支仍然只调用 `NotifyContainerRead` 或者不做通知，没有并入同一个入口。

## 修复

- `ApiListIter`、`ApiDictIter`、`ApiSetIter` 改为调用 `NotifyContainerElementRead`：每个交给回调的元素或条目
  发一个读取事件，值是子容器时把容器的观察器登记到子容器上。
- `ApiListIter` 改为按下标遍历，每个元素在读取事件之前拷贝。回调是用户代码，可能增删列表元素，原先的范围
  循环持有的迭代器会指向被移动或释放的存储。`ApiDictIter` 与 `ApiGetAttr` 同样在读取事件之前拷贝条目。
- `ApiGetAttr` 读到字典条目时发一个读取事件，`key` 为该键，并向子容器传播观察器。键不存在时不触发事件。
  对象属性的读取不变。
- 集合的成员不是容器，`ApiSetIter` 的传播在实际数据上不生效，三个迭代入口保持同一个调用形式。
- `lang/api/lang_module.h` 是下游共用的 ABI 头，本次修复只改行为，不需要改它。

## 守卫与 SPEC

- `tests/native_module/api_probe_mod.cc` 增加 `listIterChild`（经 `ListIter` 返回第一个容器元素）、
  `dictIterChild`（经 `DictIter` 返回指定键的容器值）与 `dictGetAttr`（经 `GetAttr` 读条目）三个探测函数。
- `tests/native_module/test_api_probe_container_observe.al` 增加三节：迭代入口交出的子容器带观察器，
  `GetAttr` 读条目触发事件，键不存在时不触发。
- `SPEC_zh.md` 与 `SPEC_en.md` 的读取事件表中原生模块接口一行补充三个迭代入口与 `GetAttr` 的事件语义。

## 验证记录（macOS arm64，2026-12-17）

- 修复前守卫在 `ListIter` 一节断言失败，输出为
  `AssertionError: a child handed out by ListIter carries the observers, got []`。修复后通过。
- `bash tests/run.sh --fresh --only native_module,json,http,array,math,signal,fs,re,debug,set,dict,list,sys --spec`：
  主轮 294/294，SPEC 套件 450/450；单 worker 轮 294/294；强制并行轮 293/293；压力轮 86/86。

## 审计方验收记录（2026-12-30）

守卫 `tests/native_module/test_api_probe_container_observe.al` 直跑通过。
