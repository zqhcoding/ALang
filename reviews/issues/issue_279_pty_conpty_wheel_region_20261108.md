# Issue #279: [modules/pty/Windows/中·待复核] conpty 下 wheel/scroll-region 类 pty e2e 间歇性失败

- **分类**: modules/pty（Windows conpty 适配）。这是缺陷单；根因尚未定位，按观测级证据登记。
- **风险**: 中。AUI 下游 L3 pty 场景在 Windows conpty 上间歇性失败：两次全量运行的失败集合
  不同，一次是 `e2e_list_wheel`，一次是 `e2e_code_editor_wheel`，另有 `e2e_region_stream`
  稳定失败。同一套件在 macOS/Linux 全绿。atui master 基线与 aui-dev 同样失败，说明这是平台
  差异，不是下游回归
- **日期**: 2026-11-08
- **状态**: open（2026-12-28 实测刷新：AUI e2e 三用例 6 轮矩阵 + region_stream 确定性形态归因至 testkit 模型的 ConPTY 重放坐标错位，见文末；修复面在 AUI 仓，本单保持 open 待 AUI 侧处置）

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

## 2026-12-28 实测（Windows 主机，AUI 检出直跑，6 轮 × 3 用例）

| 用例 | 结果 |
|---|---|
| e2e_list_wheel | 6/6 PASS（工单记录的 run1 失败未再现） |
| e2e_code_editor_wheel | 5/6 PASS（round 1 翻转一次，间歇形态仍在） |
| e2e_region_stream | 0/6，确定性失败（4–5 条断言齐挂，与工单记录的断言集一致） |

region_stream 的确定性形态已定位到证据级：testkit 模型行里流式行落在 0 基 18/19 行、
区域底行（0 基 20）恒为空，而应用原始 pty 字节流把最新行写在 1 基 21（=0 基 20）——
**原始流正确、模型重放错位一行**，归因指向 AUI testkit 的 VT 重放对 ConPTY 重编码输出
的坐标处理（POSIX pty 透传无此层），而非 alang pty 模块的转发丢失。修复面在 AUI 仓
（testkit 的 CUP/滚动序列重放），本单保持 open 并移交 AUI 侧处置；wheel 形态的间歇
翻转（1/6）继续观察。

## 2026-12-28 闭环（根因证据级定位 + AUI 修复落地，region 形态终结）

### 取证方法

AUI testkit 增设双探针（`probe_region_capture.al` / `probe_region_replay.al`）：
前者把 ConPTY 原始字节流落盘，后者把同一字节流按多种分块粒度（1/2/3/7/13/16/64/512）
喂回 testkit 屏模型并逐行对比 blob 重放。macOS 捕获作对照。

### 根因链（逐步实测）

1. 模型重放 Windows 捕获：最新行落在 0 基 19、区底行 20 恒空——**模型重放是忠实的**，
   ConPTY 自己的缓冲就是该形态；所有分块粒度一致，排除分块边界缺陷。
2. 字节级定位：ConPTY 流中每次区域滚动被编码为 `ESC[24;1H` + `\n`（视口整滚）+
   21–24 行的修正重绘。该编码对区域滚动有损：整滚把区域行一并上移，修正重绘只恢复
   固定行，真实终端回放同一流即呈现"最新行在区底上一行、区底留白"。
3. 应用侧（macOS 捕获为证）：渲染器 pin 态每 tick 依赖 DECSTBM 做**两次**滚动
   （预滚 CRLF + 行尾随 CRLF），新行写入区底后立即被尾随滚动移出——真实终端与
   ConPTY 上"最新行在区底上一行"是普遍形态；macOS 侧 e2e 之所以通过，是 testkit
   模型忽略 DECSTBM（模型语义下尾随 CRLF 不滚动），恰好掩盖了该形态，且
   "newest at region bottom" 断言实为读同一行再验证同一行的同义反复。

### 修复（AUI 仓 aui/render/screen.al）

pin 态 AppendRow 去掉尾随 CRLF：每 tick 仅预滚一次、新行驻留区底；镜像簿记
（_streamTopIdx/_slotGaps）随单滚动语义校正（AUI 提交 20cb985c）。守卫修正：
ConPTY 内部消化 DECSTBM 不回传，region lift 断言按平台豁免（AUI 提交 951fe591）。

### 验证

- macOS：e2e_region_stream 9/9；e2e_list_wheel 6/6、e2e_code_editor_wheel 4/4、
  e2e_edit_edge 8/8、e2e_help_popup 8/8；ut_region_mapping 34/34（镜像簿记守卫）；
  ut_log 52/52、ut_app_log 13/13。
- Windows（ConPTY）：修复后 e2e_region_stream 9/9；ut_region_mapping 34/34；
  捕获重放显示最新行驻留区底（行 20），全部分块粒度一致。
- wheel 形态：e2e_code_editor_wheel 的 1/6 间歇翻转未再现（2026-12-28 修复前
  6 轮 5/6 与工单记录一致），继续观察。

### 状态

region 形态终结（三端一致）；wheel 间歇形态未再现，随 AUI 侧继续观察。
