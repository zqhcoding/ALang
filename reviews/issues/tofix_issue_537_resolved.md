# tofix_issue_537 — observeRead 回调内 str(容器) 构造错误时用户异常被重入门错误替换

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_537_observe_read_throw_masked_20261219.md`

## 根因

回调内 `throw "bad key: " + str(c)`：`str(c)` 的整体渲染对受追踪容器逐元素发读取
事件，第一个元素的重入门检查（容器已在 notifyingContainers_ 中）抛 RuntimeError——
用户自己的 throw 尚未执行，重入门错误取而代之，真实异常不可报告。

## 修复（`lang/c/vm/core/ops/attr.cc`）

`NotifyContainerContentRead`（str/repr 的整体渲染通知）在重入窗口内（容器已在
`notifyingContainers_`）**静默渲染**：不触发事件、不抛重入门错误——渲染无法递归
投递事件，而回调构造错误文本是主流形态。**程序化读取的重入门契约不变**：
下标/get/len 路径的重入门 RuntimeError 原样保留
（`test_container_observe_reentrancy.al` 审计守卫全绿）。

## 守卫

`tests/list/test_container_observe_read_throw_parity.al`（审计方守卫，未改动）：
`caught.contains("bad key")` 转绿。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §12.4 回调规则补条：诊断渲染静默（不发事件、不抛
重入门），程序化读取契约不变。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫修复前 RED（重入门错误替换）、修复后 PASS。
- 重入门契约回归：`test_container_observe_reentrancy.al` 与
  `tests/SPEC/12_set/4_trackable/test_observe_spec.al` 直跑绿。
- list、dict、set 类目聚焦套件 `--fresh` 六轮除 #538 独立红守卫外零失败。

## 待审计方

- 两台远端主机的 list/dict/set 类目复跑在修复批次 bundle 验证轮执行。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_container_observe_read_throw_parity.al`
PASS、`test_container_observe_reentrancy.al` PASS（程序化重入门契约在 Windows 臂不回归）。

## 审计方验收记录（2026-12-30）

守卫 `tests/list/test_container_observe_read_throw_parity.al`、`tests/list/test_container_observe_reentrancy.al` 直跑通过。
