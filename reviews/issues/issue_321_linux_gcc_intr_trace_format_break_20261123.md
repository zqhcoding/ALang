# Issue #321 — [可移植性/构建·高] 诊断 trace 把裸 uint64_t 直传 %llu：Linux/gcc 构建因 -Werror=format 断裂（Linux 主机实机门禁抓获）

- **分类**: 运行时问题。协程诊断 trace 与平台格式差异交互，导致构建断裂
- **风险**: 高。Linux 是权威的泄漏门禁平台，构建断裂会阻塞全部门禁。与
  #300 的 capability 开关断裂同族：LP64 下 `uint64_t` = `unsigned long`，
  与 `%llu`（`unsigned long long`）不匹配。clang 不报、MSVC 不报，
  gcc 在 `-Werror=format` 下直接失败。
- **日期**: 2026-11-23（红方在 Linux 主机实机门禁构建中抓获）
- **状态**: resolved（同会话修复）。原立单号 #313 与同日开发者会话单重号，
  2026-11-24 迁移为 #321（#313 归跨模块属性初始化器单）。
  `lang/c/vm/core/intrinsics.cc` 中两处 `[INTR-TRACE]` 站点（load/call）把
  `E().currentCoro_->logCoroId` 裸传给 `%llu`，修复为补
  `static_cast<unsigned long long>`（与 park 站点的既有写法一致）。
  Linux 主机实机 release 构建验证 rc=0。

## 观测行为（Linux 主机实机，gcc，release）

```
intrinsics.cc:360:55: error: format '%llu' expects argument of type
  'long long unsigned int', but argument 3 has type 'uint64_t'
  {aka 'long unsigned int'} [-Werror=format=]
cc1plus: all warnings being treated as errors
```

intrinsics.cc:42（load）与 :360（call）问题相同；:525（park）因已有显式 cast
而不暴露。同一提交内三处站点出现两种写法，遗漏范围一目了然。

## 复现

```bash
# Linux x86-64（gcc，uint64_t = unsigned long）：
bash build.sh -i   # intrinsics.cc 编译失败，-Werror=format
```

## 复现测试用例

构建门禁本体（Linux 主机聚焦套件的构建步）即复现与验收，无需新提交守卫文件；
全量 `-Werror` 构建通过即为关单判据。

## 根因

`80cd08f08`（诊断 trace 批次）在 intrinsics.cc 新增三处 `[INTR-TRACE]`
站点，load/call 两处漏加平台宽度 cast。macOS（clang，同为 LP64）与
Windows（MSVC，不把该告警当错误）均不暴露，只有 Linux/gcc 构建断裂。
在门禁频率规程（每批次三平台构建）缺失的情况下，这是典型的漏网形态。
