# Issue #279 — [modules/pty/Windows/中·待复核] conpty 下 wheel/scroll-region 类 pty e2e 间歇性失败

- **分类**: modules/pty（Windows conpty 适配）——缺陷（根因未定位，观测级立案）
- **风险**: **中**：AUI 下游 L3 pty 场景在 Windows conpty 上间歇性红（两次全量运行失败集合不同：一次 `e2e_list_wheel`，一次 `e2e_code_editor_wheel`，另有 `e2e_region_stream` 稳定失败）；macOS/Linux 同套件 102/102 全绿。atui master 基线与 aui-dev 同败，属平台差异非下游回归
- **日期**: 2026-11-08
- **状态**: open（待红队复核根因）

## 现象（Windows 11 conpty，al.exe 直跑套件）

| 场景 | 断言失败（两次运行） |
|---|---|
| e2e_list_wheel | `wheel: viewport starts at item 5`、`wheel: item 0 visible again`、`wheel: item 0 back at top`（run1）/ 整场未挂（run2） |
| e2e_code_editor_wheel | 整场未挂（run1）/ 挂（run2，断言同族） |
| e2e_region_stream | `stream lines flowing`、`stream progresses`、`newest line at region bottom`、`stream continued during input`、`scroll region lifted`（两次均挂，稳定） |

特征：**wheel 类间歇**（时序敏感）、**scroll region 类稳定**（行为差异）。

## 复现入口

AUI（或 ATUI）仓 `tests/e2e/e2e_list_wheel.al`、`tests/e2e/e2e_code_editor_wheel.al`、
`tests/e2e/e2e_region_stream.al`，`al.exe <file>` 直跑即可（L3 场景自含 pty.spawn）。
建议在 modules/pty 的 conpty 实现上做一个最小化独立复现后再归因。

## 疑似方向（未验证）

1. conpty 对 SGR/DECSET（scroll region: DECSTBM）输入的解析/回显行为与
   unix pty 的直通模型不一致（region 类稳定失败的候选根因）；
2. conpty 输出缓冲/事件投递的时序抖动使 wheel 注入后立即断言读到旧帧
   （wheel 类间歇失败的候选根因）；
3. pty.spawn 在 conpty 下的尺寸协商（rows/cols）与 resize 事件投递时点差异。
