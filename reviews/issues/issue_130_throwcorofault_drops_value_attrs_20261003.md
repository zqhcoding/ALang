# Issue #130: [故障语义] ThrowCoroFault 丢弃 value/extAttrs：sys.exit(7) 经 .result 观察重抛后 .code 丢失（确定性失败，3/3）

- **分类**: 协程运行时（故障传播语义保真）
- **风险**: 中（类型化异常对象的属性在观察点丢失，例如 SystemExit 的 .code、OSError 的 .errno/.path。
  顶层 rethrow 后以错误码 0 退出）
- **日期**: 2026-10-03
- **状态**: resolved。2026-10-10 审计方验收通过：守卫测试按 ×3 模式运行，全量套件通过。原记录：faultExtAttrs 写入帧，ThrowCoroFault 重建 extAttrs。2 个看护测试各跑 ×3 轮，全部通过

## 现象

协程内未捕获的 `sys.exit(7)`，其故障经 `.result` 观察时会重抛为 SystemExit。但
`ThrowCoroFault`（vm.cc:21934-21963）用 4 参构造器重建异常，不带 value 槽与
extAttrs，因此观察者拿不到 `.code`：

```
test_co_fault_result_typed_attrs.al: AttributeError: exception info has no attribute 'code'
```

对比：切片尾的 rethrow（21839-21860）保留 extAttrs，`ThrowGeneratorFault`（22217+）
重建完整形状，只有观察点这一条路径漏掉了。后果：rethrow 到顶层时，Run() 的 SystemExit 分支
以 0 退出（exit(7) 变成 exit(0)）。

## 修复方向

ThrowCoroFault 携带 value/extAttrs，与 ThrowGeneratorFault 的重建方式一致；重复观察时仍保持幂等。

## 复现

```bash
output/bin/al tests/coroutine/test_co_fault_result_typed_attrs.al
```

## 关联

- `test_co_fault_result_typed_attrs.al`（当前失败，覆盖 .result、.wait、幂等三段）
