#440 — [vm/memory] PopFrame 失败导入路径在释放命名空间后读取 className（use-after-poison）

- 类别：VM / 内存安全（释放后读）
- 风险：中（失败导入路径必现的堆外读；release 构建下读到的内存通常尚未被复用，表现为潜伏缺陷，ASan 构建下直接中止）
- 日期：2026-12-07
- 状态：Resolved（同日修复，修复随 ABI 整备验证轮落盘）

## 观测行为（实测）

ASan 构建运行 `tests/module/test_import_failure_paths.al`（场景 3/4：模块体在
import 期 throw）必现中止：

```
ERROR: AddressSanitizer: use-after-poison on address 0x...fe47
    #0 std::string::__is_long() const
    #3 std::string::data() const
    #4 std::__string_hash<char>::operator()(const std::string &)
    #8 std::unordered_set<std::string>::insert(const std::string &)
    #9 lang::vm::VM::PopFrame(bool)+0x548
   #10 VM::EvalOrExec(...)::$_1::operator()(Exception&)+0x288
```

被读地址位于刚被 slab 释放（path=rc）的 232 字节节点内；REFREC 记录显示
PopFrame 内联的 GcUnref 将命名空间对象 rc 从 1 减到 0 触发立即释放。
release 构建下同一脚本正常通过，缺陷仅在 sanitizer 视角显形。

## 影响

失败导入（模块体抛异常）路径每次执行都对已释放内存做一次哈希读。
release 构建通常无直接症状（潜伏缺陷）；若 className 的堆缓冲恰被复用，
failedModuleNames_ 可能记录脏数据，后续同名重试导入报出错误错误信息。

## 根因

`VM::PopFrame(bool unwinding)`（lang/c/vm/vm.h）的失败分支先
`GcUnref(moduleObject)` 再 `failedModuleNames_.insert(dead.moduleObject->className)`。
模块体抛异常时，帧持有命名空间对象的最后一个引用（InitImportedModule 的
GcNew+GcRef 是唯一引用；kModuleNsFlag 只豁免环收集器的岛判定，不豁免
rc 归零的立即释放），减到 0 即释放，随后的 className 读取落在释放后内存。
该读后置模式由 ad564010e（序列化导入并闭合失败路径泄漏）引入。
此前未暴露的原因：常规验证轮使用 release 构建，且 module 类目的聚焦回归
在 sanitizer 构建切换后未再完整跑过。

## 复现

```
bash build.sh -A          # ASan 构建
output/bin/al tests/module/test_import_failure_paths.al
```

在测试场景 3 `import imp_guard_fail` 处中止；release 构建不显性出错。

## 修复

在 GcUnref 之前把 className 快照进局部 `std::string`，再以
`failedModuleNames_.insert(std::move(...))` 入集。修复后 ASan 构建下
`tests/module/test_import_failure_paths.al` 完整通过，
`bash tests/run.sh --only module,codec` 全绿。
