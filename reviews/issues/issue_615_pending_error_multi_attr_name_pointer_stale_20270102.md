# issue_615: 经原生调用边界重新抛出的多属性错误丢失属性（PendingError 的属性名指针随副本数组扩容失效）

- **类别**: 运行时 / 原生模块接口（`PendingError` 交给模块的属性名数组）
- **风险**: 中（门控运行中，回调经 `array.apply` 的原生调用边界抛出的 `CapabilityError` 丢失 `.resource` 属性，宿主按属性
  降级的逻辑失效；重新上报时读取的是已释放的内存）
- **日期**: 2027-01-02
- **状态**: open（守卫已写入仓库，修复前判负）

## 现象

门控运行（`--permission`）里，`fs.writeFile` 被拒绝时抛出 `CapabilityError`，直接捕获时 `.capability` 与 `.resource` 两个属性
都能读到。同一个拒绝如果发生在 `array.apply` 的回调里，错误经原生调用边界重新抛出后只能读到 `.capability`，读取
`.resource` 报 `AttributeError`。消息与异常类型不受影响。

## 复现测试用例

`tests/array/test_array_apply_callback_capability_attrs.al`（驱动，派生带 `--permission` 的子进程）；子进程夹具
`tests/array/array_apply_capability_attrs_probe.al`（文件名不以 `test_` 开头，不被套件当作用例执行）。

```
cd <checkout>
output/bin/al tests/array/test_array_apply_callback_capability_attrs.al
```

修复前的输出（退出码 1）：

```
direct: CapabilityError capability=fs.write resource=cap_denied_probe.txt
via apply: CapabilityError capability=fs.write resource=<AttributeError>
[AL3001] tests/array/test_array_apply_callback_capability_attrs.al:24:4: AssertionError: the denied write caught after array.apply must report both attributes, got: ...
```

## 实测结果

macOS arm64 release 构建，2027-01-02，同一进程内先后做两次拒绝写：

| 捕获位置 | 类型 | `.capability` | `.resource` |
|---|---|---|---|
| 直接 `try/catch` | `CapabilityError` | `fs.write` | `cap_denied_probe.txt` |
| `a.apply(Denied)` 之外的 `try/catch` | `CapabilityError` | `fs.write` | 读取时 `AttributeError` |

连续 3 次运行结果相同。单属性错误不受影响：`tests/array/test_array_param_safety.al` 里抛 `ValueError` 的回调在
`array.apply` 之外正常捕获。

ASan 构建（macOS arm64，`ASAN_OPTIONS=detect_leaks=0`）运行同一子进程夹具：`heap-use-after-free`，读取发生在用属性名指针构造
`std::string` 的 `strlen` 中（调用链为 `std::string(char const*)` → `std::pair<std::string, ExceptionAttrValue>`，即重新上报错误时
登记属性的路径），进程以退出码 134 结束。

## SPEC 依据

SPEC §8.3.5.15 规定 `CapabilityError` 携带 `.capability`（能力名）与 `.resource`（资源）。SPEC §20 规定门控拒绝抛出可捕获的
`CapabilityError`，携带这两个属性，供宿主捕获后降级。异常经过哪条路径到达捕获点不改变它的属性。

`lang/api/lang_module.h` 对 `PendingError` 的约定：填充的字符串是 VM 持有的副本，在下一次 `PendingError` 调用或本线程的下一次
VM 调用入口之前保持可读，属性数组遵循同一窗口。

## 根因方向

`lang/c/vm/module_api.cc` 的 `ApiPendingError`：属性名的副本存放在局部的 `std::vector<std::string>`，循环里每加入一个名字就
立刻把 `back().c_str()` 存入指针数组。错误带有两个属性时，第二次 `push_back` 触发数组扩容，第一个字符串对象被移动到新的
存储；短字符串的内容保存在字符串对象内部，先前存下的指针指向已释放的旧存储。`array.apply` 在 `PendingError` 返回后用
这些指针重新上报错误，失效的指针读出的名字不能登记为属性。`CapabilityError` 固定携带 `capability` 与 `resource` 两个短名
属性，是第一个受影响的错误类型。

编译器的字符串池为同一问题使用了地址稳定的容器 `vm::StableVector<std::string>`（`lang/c/compiler/compiler.h`）。

## 影响

`CapabilityError` 的两个属性是宿主在门控运行中判断被拒绝的能力与资源的唯一来源。回调经由原生调用边界抛出该错误时
（`array.apply` 的回调执行被拒绝的操作），宿主读不到 `.resource`。读取失效指针属于读取已释放内存，是否崩溃取决于
内存是否已被复用。

## 修复方向

属性名副本改用地址稳定的容器，或在加入任何元素之前按属性数量一次性预留容量；全部名字加入之后再统一生成指针。

## 验收标准

1. `tests/array/test_array_apply_callback_capability_attrs.al` 通过，退出码 0。
2. ASan 构建下同一守卫没有 AddressSanitizer 报告。
3. `tests/array` 与 `tests/native_module` 类目通过。

## 关联

由修复提交 `cd5b28841`（原生调用边界的所有权）引入：该提交把属性名从被清空的报告中复制到副本数组，修复了一个属性名
悬空的问题，副本数组自身的扩容使第二个及之后的属性名指针失效。
