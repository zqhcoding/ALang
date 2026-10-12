# Issue #175 — [render/中] RegionScreen 帧管线把固定区之上的浮流行静默丢弃：overlay 画入 buffer 但永不编码、移除也不还原

- **问题编号**: 175
- **问题分类**: 语义缺陷（ATUI-04 §6.2 RegionScreen 帧管线：浮层 cell 进入基线但从不输出）
- **风险等级**: 中（RegionScreen 模式的浮层/弹窗完全不可用；静默丢失无报错。FreeAccess 等全屏下游未使用该模式，故未暴露）
- **日期**: 2026-10-12
- **状态**: open（ATUI 下游会话审查帧管线时发现，代码级证据充分，未做运行时复现——直接可从控制流读出）

## SPEC 中预期行为引用

`ATUI-04-渲染引擎.md` §6.2 RegionScreen 时序：

- 固定区（FixedRegion）由 ATUI 完全管理（CellBuffer 子区域 + 差分输出）；
- Overlay（临时弹窗，ZOrder 管理）**绘制于任意位置**、关闭后差分还原——
  该承诺对 RegionScreen 同样成立（§6.2 的 Overlay 条目未限定屏幕模型）。

即：RegionScreen 下，浮层画在流区（固定区之上）的 cell 应当被编码输出，
浮层移除后这些行应还原。

## 实际实现证据

`atui/render/screen.al` `RegionScreen.BuildFrame`（行 382-415）：

```al
rows = _buf.DiffFrame()
changed = []
top = FixedTop()
for y : rows["changedRows"] {
    if y >= top {
        changed.append(y)        # ← 固定区之上的行被过滤
    }
}
...
_buf.Commit()                    # ← 但基线照常提交全部行
```

控制流结论：

1. 浮层画入流区行的 cell 进入 changed 集，但被 `y >= top` 过滤——**永不编码**；
2. `_buf.Commit()` 仍把这些行的内容写入基线（prevCells）——下一帧这些行若
   内容不变则 diff 视为「无变化」，即使补编码也再无机会；
3. 浮层移除同理：其还原行同样在 top 之上被过滤，基线却已翻转——**终端上
   浮层残留永不清理**。

净效果：RegionScreen 模式下任何 PushOverlay 到流区的浮层「画了但看不见」，
关闭协议也不还原；差分账本与终端实际状态从此分叉。

## 根因方向

过滤语义与 Commit 范围不一致。两条修复路线（spec 需先定夺语义）：

1. **浮层行纳入编码**：RegionScreen 也输出 top 之上的 changed 行（流区由
   应用/浮层独占的行——需与流式 AppendLine 的滚动语义协调：浮层行随流滚动
   会错位，这正是当初过滤的动机）；
2. **Commit 同步过滤**：基线只提交编码过的行，top 之上保持「脏」——浮层行
   每帧重算 diff，但除非有编码窗口否则永不落地（等价于承认 RegionScreen
   不支持流区浮层，把该约束写进 spec 并在 PushOverlay 时对流区 bounds 显式
   报错——fail fast 优于静默丢弃）。

## 复现命令

```bash
cd ~/repo/atui
# 任一 RegionScreen fixture 中：
#   app.PushOverlay(浮层 widget)；浮层 SetBounds 落在 FixedTop() 之上
# → 浮层内容不出现在编码输出；Close 后亦无还原序列。
AL_MODULE_PATH=native/lib output/bin/al tests/e2e/e2e_region_stream.al
```
