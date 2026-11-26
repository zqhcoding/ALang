# Issue #49: SPEC §26/§27 异常目录失实族：除零消息、迁移注记、strerror/.signal 无实现、§27.7 小写断言

- **分类**：SPEC 一致性（错误格式 + 内置异常目录）
- **风险等级**：中（typed-catch/迁移指引会被误导）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §E

## 现象（均在基线 `78cdcb41` 验证）

### 1. §26.4 整数除零消息错误
14382 行区段 @78cdcb41：`x = 10 / 0 ... <: e.message  # "division by zero"`。实现的整数路径抛 `"should not div 0"`（`lang/c/vm/vm.cc`）；`10.0 / 0` 才是 `"division by zero"`；`10 % 0` 抛 `"modulo by zero"`（正确）。SPEC 测试用 `contains("div")` 做保底匹配，所以该差异未暴露。

### 2. §27.5.1 迁移注记误导（偏高）
14570 行区段："由于新类均以子类形式挂载，既有的 `catch e : RuntimeError` 对这些新类的匹配行为以继承链为准"，这一措辞暗示旧 catch 仍兼容。实现层级（`lang/c/vm/vm.h`）：NameError → Exception、LookupError → Exception（IndexError/KeyError → LookupError）、TypeError → Error，均不经过 RuntimeError；实测 `catch e : RuntimeError` 不能捕获 IndexError。旧代码按注记迁移会失配。

### 3. §27.3 两个属性无实现
- `OSError .strerror`（14524 行区段）：全仓无 `"strerror"` ext attr 投递点；fs/os 只投递 `.path`/`.errno`。
- `ProcessError .signal`（14531 行区段）：注记称"仅信号终止时设置"，但实现只投递 `.exitCode`/`.cmd`，没有 `.signal`。

### 4. §27.7 小写断言按原文必失败
14738 行区段：`assert(type(e).name == "exception")`。原生类构造固定 `className = "Exception"`，实测输出大写；§27.1（14485 行区段）自己也写的是大写。小写只在 className 为空时作为回退值（`vm.cc:8143`），并用于 catch 匹配兼容。

### 5. §27.5.14 两处过时/自相矛盾
- 14708–14715 行区段节首"除 NotImplementedError 外，当前语言表面无触发它们的抛出点"，与同表 MemoryError 行"GC 堆分配失败（std::bad_alloc 在 VM 边界转换为本类）"矛盾：该转换已实现（vm.cc bad_alloc → MemoryError 致命渲染），全称断言不成立。
- RecursionError 行"托管递归深度超限（需 VM 深度计数器）"。深度计数器已存在（`maxFrameDepth_`/`AL_RECURSION_LIMIT`，超限抛 RuntimeError，见 §24.7），"预留"的仅是 RecursionError 类名本身。

### 6. 关联修正（随 #30 联动）
- §27.5.2 SystemExit 顶层重抛示例依赖的路径当前损坏（归 issue #30）；§27.3 缺 fs UTF-8 `ValueError` 的 `.position` 扩展属性行（实现确有，`fs_adapter.cc` ThrowTypedErrorEx），宜在本单一起补表。

## 复现

```bash
./output/bin/al -c 'try { x = 10 / 0 } catch e { <: e.message }'   # should not div 0（SPEC 称 division by zero）
./output/bin/al -c 'try {
    y = [1][5]
} catch e : RuntimeError {
    <: "matched"
} catch e {
    <: type(e).name
}'    # IndexError 落入 catch-all（catch RuntimeError 不再匹配）
```

## 修复方案建议（供开发者合入）

1. §26.4 注释改为实际消息（或统一整数除零消息为 "division by zero"；实现侧改动需评估测试影响，另议）。
2. §27.5.1 改写为"这些新类现挂载于 Exception/LookupError/Error 之下，`catch e : RuntimeError` 不再捕获它们，需改用新类名或 `catch e : Exception`"。
3. `strerror`/`.signal` 行删除或标注【预留】（或补实现，另立功能单）；补 ValueError(fs UTF-8) `.position` 行。
4. §27.7 断言改 `"Exception"`；§27.5.14 节首改为"除 NotImplementedError 与 MemoryError（bad_alloc 致命渲染）外无触发点；二者均不可经 try/catch 捕获"；RecursionError 行改"递归限制现抛 RuntimeError（见 §24.7）；类名为未来特化预留"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；§27.5.2 重抛崩溃归 #30；type(e).name 大小写族归 #36
