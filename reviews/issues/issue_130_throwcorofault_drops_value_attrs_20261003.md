# Issue #130 — [故障语义] ThrowCoroFault 丢弃 value/extAttrs：sys.exit(7) 经 .result 观察 .code 丢失（确定性红，3/3）

- **分类**: 协程运行时（故障传播保真）
- **风险**: **中**（类型化异常属性在观察点丢失：SystemExit .code / OSError .errno/.path 等；
  顶层 rethrow 以错误码 0 退出）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：faultExtAttrs 落帧 + ThrowCoroFault 重建 extAttrs；看护 2 个 ×3 轮全绿）

## 现象

协程内未捕获 `sys.exit(7)` → 故障经 `.result` 观察重抛为 SystemExit，但
`ThrowCoroFault`（vm.cc:21934-21963）用 4 参构造器重建异常——不带 value 槽与
extAttrs → 观察者拿不到 `.code`：

```
test_co_fault_result_typed_attrs.al: AttributeError: exception info has no attribute 'code'
```

对比：切片尾 rethrow（21839-21860）保留 extAttrs；`ThrowGeneratorFault`（22217+）
重建完整形状——观察点路径独漏。后果：rethrow 到顶层时 Run() 的 SystemExit 分支
以 0 退出（exit(7) 变 exit(0)）。

## 修复方向

ThrowCoroFault 携带 value/extAttrs（对齐 ThrowGeneratorFault 的重建）；重复观察幂等保持。

## 复现

```bash
output/bin/al tests/coroutine/test_co_fault_result_typed_attrs.al
```

## 关联

- `test_co_fault_result_typed_attrs.al`（红：.result / .wait / 幂等三段）
