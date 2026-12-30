# Issue #537: [container·中低] observeRead 回调内以 str(容器) 构造错误消息时，用户异常被重入门错误替换

- 类别：可追踪容器
- 风险：中低（回调抛出的真实异常不可报告：捕获到的是重入门 RuntimeError）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_537.md）

## 现象（实测，macOS arm64 release）

```al
d = {"k": 1}
d.observeRead(function(c, key) {
    throw "bad key: " + str(c)
})
try { x = d["k"] } catch e { print(str(e)) }
# 捕获到 "cannot read this container inside its own observeRead callback..."
# 期望：用户的 "bad key: ..." 异常
```

读重入门（`lang/c/vm/core/ops/attr.cc:126-131`）在回调内 `str(c)` 渲染容器时触发（str 分支按元素通知读取），替换了用户异常——异常链失真。

## 复现测试用例

`tests/list/test_container_observe_read_throw_parity.al`（守卫已写入仓库，当前 RED：`the user's exception was masked by the re-entrancy guard`）。

## SPEC 引用

§12.4（观察回调契约；未规定回调内异常与重入门的交互——按主流语义回调异常应原样传播）。

## 修复方向

通知层 catch 回调异常后转投用户异常（重入门检查只在用户异常不存在时生效）；或在重入门错误中附原始异常链。SPEC 补写。
