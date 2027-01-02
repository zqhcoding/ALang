# issue_619: 类值作为原生调用的参数时每次调用泄漏一个函数引用并永久保留类可调用对象

- **类别**: 运行时 / 原生模块接口（类值参数的调用作用域登记）
- **风险**: 中（每次把类值传给原生函数泄漏 104 字节，线性增长；对应的类可调用对象的引用计数永不回落，`eval` 创建的类
  在脚本退出前无法回收）
- **日期**: 2027-01-02
- **状态**: open（守卫已写入仓库，修复前判负）

## 现象

把类值作为参数调用原生函数（例如 `api_probe_mod.retainRelease(ProbeKlass)`），原生侧做 Retain 再 Release，调用返回后
本次调用为类值建立的函数引用没有被释放。循环调用时进程常驻内存按每次 104 字节线性增长，`gc.collect("full")` 不回收。
传入函数值时同一调用不增长。

ASan 构建下（Linux，开启 LeakSanitizer）进程退出时报直接泄漏，分配点为 `ConvertVmSlotToLangSlot` 的类值分支。

## 复现测试用例

`tests/native_module/test_native_module_class_arg_leak_free.al`（需要先构建 `tests/native_module` 的原生模块，
`bash tests/run.sh --test native_module/test_native_module_class_arg_leak_free.al` 会先行构建）。

```
cd <checkout>
output/bin/al tests/native_module/test_native_module_class_arg_leak_free.al
```

修复前的输出（退出码 1）：

```
[AL3001] tests/native_module/test_native_module_class_arg_leak_free.al:47:8: AssertionError: a class value handed to a native call is not released after the call
```

## 实测结果

macOS arm64 release 构建，2027-01-02，先预热 20000 次调用，再连续四轮各做 50000 次 `retainRelease(ProbeKlass)`，
每轮结束后 `gc.collect("full")`：

| 轮次 | 本轮常驻内存增长（KB） |
|---|---|
| 1 | 5664 |
| 2 | 5504 |
| 3 | 5504 |
| 4 | 5488 |

Linux x86_64 ASan 构建，同一日，循环 2000 次同一调用后退出，LeakSanitizer 报告：

```
Direct leak of 208000 byte(s) in 2000 object(s) allocated from:
    #1 ... in lang::vm::ConvertVmSlotToLangSlot(lang::vm::VM*, lang::vm::Slot const&) .../lang/c/vm/module_api.cc:835
    #2 ... in lang::vm::VM::InstCallMethod(long) .../lang/c/vm/core/ops/call.cc:2150
Indirect leak of 48 byte(s) in 1 object(s) allocated from:
    #1 ... in lang::vm::VM::InstDefineClass(long) .../lang/c/vm/core/ops/class_ops.cc:417
SUMMARY: AddressSanitizer: 208048 byte(s) leaked in 2001 allocation(s).
```

每次调用泄漏一个对象，2000 次调用泄漏 2000 个；间接泄漏的 48 字节是脚本里定义的类的可调用对象，被这 2000 个引用保留。

同一现象使 `tests/native_module/test_api_probe_call_throw_retain.al` 在 Linux ASan 构建下退出码为 1：用例自身打印
`PASS api probe call throw retain` 之后，LeakSanitizer 在进程退出时报告一个 104 字节的直接泄漏（同一分配点）。

## 根因方向

`lang/c/vm/module_api.cc` 的 `ConvertVmSlotToLangSlot` 在类值分支里新建 `LangFuncRef`、对类可调用对象执行 `retain()`
并登记到原生持有表，然后把 `LANG_SLOT_CLASS` 类型的槽位交给 `RegisterScopeHandout`。`RegisterScopeHandout` 的分支只登记
`LANG_SLOT_STRING`、`LANG_SLOT_BYTES`、`LANG_SLOT_OBJECT`、`LANG_SLOT_ITERATOR`、`LANG_SLOT_FUNCTION` 五种类型，
类值落入默认分支不被登记；释放侧 `ReleaseHandoutResource` 的分支同样没有类值类型。调用作用域结束时清扫表里没有这个
引用，它不会被释放。

## 影响

任何接收类值参数的原生函数每次调用泄漏 104 字节，并把该类的可调用对象的引用计数加一且永不回落。常驻类的可调用对象本来
就与进程同寿，损失限于泄漏的引用；`eval` 或动态创建的类在脚本退出前无法整类回收。

## 修复方向

调用作用域的登记与释放两侧补上类值类型：未被执行 Retain 的类值引用随作用域释放，释放时同时撤销对类可调用对象的
`retain()` 与原生持有表里的登记；被执行 Retain 的类值按 Retain / Release 的既有约定处理。

## 验收标准

1. `tests/native_module/test_native_module_class_arg_leak_free.al` 通过，退出码 0。
2. Linux ASan 构建下 `tests/native_module/test_api_probe_call_throw_retain.al` 与新守卫退出时没有 LeakSanitizer 报告。
3. `tests/native_module` 类目通过。

## 关联

由提交 `079d9772e`（原生模块接口定稿，类值经函数引用交给原生侧）引入。审计 #604 的守卫 `test_api_probe_call_throw_retain.al`
时在 Linux ASan 构建的退出报告中发现；该泄漏不在 #604 的修复范围内，#604 的修复提交是 `cd5b28841`。
