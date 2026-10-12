# Issue #174 — [app/中] Immediate 模式绘制先于帧缓冲清空执行：立即绘制内容永远无法到达终端

- **问题编号**: 174
- **问题分类**: 语义缺陷（ATUI-04 §7 双渲染模式 / ADR-3：Immediate 模式的文档化能力不可用）
- **风险等级**: 中（功能整体失效但无崩溃；下游当前未使用该模式，故长期未暴露）
- **日期**: 2026-10-12
- **状态**: open（ATUI 下游会话审查帧管线时发现，代码级证据充分，未做运行时复现——直接可从控制流读出）

## SPEC 中预期行为引用

`ATUI-04-渲染引擎.md` §7（双渲染模式，ADR-3）与 `ATUI-07-应用内核.md` §2：

- Retained 模式之外，App 提供 `Immediate(fn)`：调用方在**每帧**获得一个全缓冲
  Surface 直接绘制，与组件树内容**同帧合成**输出到终端。

即：fn 内绘制的 cell 必须进入当帧编码输出。

## 实际实现证据

`atui/app/app.al` `_RenderFrame`（行 876 附近）：

```al
function _RenderFrame(force) {
    if config.immediateMode && _immediateFn != void {
        f = _immediateFn
        f(SurfaceOverBuffer(screen.Buffer(), void, _immOwner))
    }
    frame = screen.BuildFrame(force)      # ← 此处 _BeginFrame 执行 _buf.Clear(0,0)
    ...
}
```

而 `atui/render/screen.al` `_BeginFrame`（行 173-181）在**每次** BuildFrame 开头把
CellBuffer 清回默认底色（"reset the buffer to the default background so each
frame's content model is rebuilt from a clean slate"，含全行 dirty 标记）。

控制流结论：fn 绘制的所有 cell 在 BuildFrame 第一步即被擦除，随后的 diff/编码
只看组件树内容——**Immediate 绘制在到达编码器之前必然丢失**。任何依赖
Immediate 模式的应用（fn 内画覆盖层/调试叠层/自绘内容）将一帧也看不到自己的
绘制。

## 根因方向

执行顺序颠倒：Immediate 绘制应发生在 `_BeginFrame` 清空**之后**、组件树绘制
**之前或之后**（语义上 Immediate 与组件树同帧合成，z 序先后需 spec 定夺——
建议：Immediate 后画、覆盖组件树，作为最高层；或提供层级参数）。修法是把
fn 的调用点移入 Screen.BuildFrame 的清空之后（例如 BuildFrame 接受可选的
immediate 回调，或 App 在调用 BuildFrame 前手动分步：BeginFrame → fn →
组件树绘制 → diff/编码——后者需要把 BuildFrame 拆相）。

## 复现命令

```bash
cd ~/repo/atui
# 任一 e2e fixture 开头加：
#   app.SetImmediate(function(surface) { surface.SetStr(0, 0, "IMM", void) })
# 并以 AppConfig().immediateMode = true 运行；任一帧的编码输出中不会出现
# "IMM"（Buffer 快照与编码帧均无），组件树内容照常。
AL_MODULE_PATH=native/lib output/bin/al tests/e2e/e2e_examples.al
```
