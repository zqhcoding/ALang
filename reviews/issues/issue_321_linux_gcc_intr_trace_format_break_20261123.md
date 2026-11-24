# Issue #321 — [可移植性/构建·高] 诊断 trace 的裸 uint64_t 直传 %llu：Linux/gcc 构建 -Werror=format 断裂（Linux 主机实机门禁抓获）

- **分类**: 运行时（协程诊断 trace × 平台格式差异）——构建断裂
- **风险**: **高**——Linux 是权威泄漏门禁平台，构建断裂阻塞全部门禁；与
  #300 的 capability 旗标断裂同族（LP64 下 `uint64_t` = `unsigned long`，
  与 `%llu`（`unsigned long long`）不匹配，clang 不暴露、MSVC 不暴露，
  gcc `-Werror=format` 硬失败）。
- **日期**: 2026-11-23（红方 Linux 主机实机门禁构建抓获）
- **状态**: **resolved（同会话修复）**（原立单号 #313 与同日开发者会话单撞号，2026-11-24 迁移为 #321；#313 归属跨模块属性初始化器单）——`lang/c/vm/core/intrinsics.cc`
  两处 `[INTR-TRACE]` 站点（load/call）裸传 `E().currentCoro_->logCoroId`
  给 `%llu`，补 `static_cast<unsigned long long>`（与 park 站点的既有写法
  对齐）。Linux 主机实机 release 构建验证 rc=0。

## 观测行为（Linux 主机实机，gcc，release）

```
intrinsics.cc:360:55: error: format '%llu' expects argument of type
  'long long unsigned int', but argument 3 has type 'uint64_t'
  {aka 'long unsigned int'} [-Werror=format=]
cc1plus: all warnings being treated as errors
```

intrinsics.cc:42（load）与 :360（call）同病；:525（park）已有显式 cast
不暴露——同一提交内的三处站点两种写法并存，漏改面清晰。

## 复现

```bash
# Linux x86-64（gcc，uint64_t = unsigned long）：
bash build.sh -i   # intrinsics.cc 编译失败，-Werror=format
```

## 复现测试用例

构建门禁本体（Linux 主机聚焦套件构建步）即复现与验收，无需新落盘守卫；全量
`-Werror` 构建通过即关单判据。

## 根因

`80cd08f08`（诊断 trace 批次）在 intrinsics.cc 新增三处 `[INTR-TRACE]`
站点，load/call 两处漏加平台宽度 cast；macOS（clang，同 LP64）与
Windows（MSVC，不把该告警当错误）均不暴露，仅 Linux/gcc 断裂——
门禁频率规程（每批次三平台构建）缺失时的典型漏网形态。
