# Issue #279: [modules/pty/Windows/中·待复核] conpty 下 wheel/scroll-region 类 pty e2e 间歇性失败

- **分类**: modules/pty（Windows conpty 适配）。这是缺陷单；根因尚未定位，按观测级证据立案。
- **风险**: 中。AUI 下游 L3 pty 场景在 Windows conpty 上间歇性失败：两次全量运行的失败集合
  不同，一次是 `e2e_list_wheel`，一次是 `e2e_code_editor_wheel`，另有 `e2e_region_stream`
  稳定失败。同一套件在 macOS/Linux 全绿。atui master 基线与 aui-dev 同样失败，说明这是平台
  差异，不是下游回归
- **日期**: 2026-11-08
- **状态**: open（待开发方复核根因）

## 现象（Windows 11 conpty，al.exe 直跑套件）

| 场景 | 断言失败（两次运行） |
|---|---|
| e2e_list_wheel | `wheel: viewport starts at item 5`、`wheel: item 0 visible again`、`wheel: item 0 back at top`（run1）/ 整场无失败（run2） |
| e2e_code_editor_wheel | 整场无失败（run1）/ 失败（run2，断言同族） |
| e2e_region_stream | `stream lines flowing`、`stream progresses`、`newest line at region bottom`、`stream continued during input`、`scroll region lifted`（两次均失败，稳定） |

特征分两类：wheel 类用例间歇性失败，对时序敏感；scroll region 类用例稳定失败，指向行为差异。

## 复现入口

AUI（或 ATUI）仓的 `tests/e2e/e2e_list_wheel.al`、`tests/e2e/e2e_code_editor_wheel.al`、
`tests/e2e/e2e_region_stream.al`，用 `al.exe <file>` 直跑即可（L3 场景自含 pty.spawn）。
建议先在 modules/pty 的 conpty 实现上做一个最小化独立复现，再归因。

## 疑似方向（未验证）

1. conpty 对 SGR/DECSET（scroll region: DECSTBM）输入的解析或回显行为，与
   unix pty 的直通模型不一致。这是 region 类稳定失败的候选根因；
2. conpty 输出缓冲和事件投递的时序抖动，使 wheel 注入后立即断言时读到旧帧。
   这是 wheel 类间歇失败的候选根因；
3. pty.spawn 在 conpty 下的尺寸协商（rows/cols）与 resize 事件投递时点存在差异。

## 复核（2026-12-07）

审计方复核：本机（macOS arm64）无法驱动 Windows 宿主症状面，状态无变化；随 Windows 实机验证批次一并处理。
