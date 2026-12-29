# issue_582: VM 卸载原生模块时以错误类型 delete API 结构（new/delete 类型错配）

- **类别**: 内存安全 / VM 生命周期（lang/c/vm/vm.cc，ModuleApiState 所有权）
- **风险**: 中（UB：以 304 字节的内嵌子对象类型释放 456 字节的拥有者分配；MSVC 的 sized delete 路径下是真实的类型错配释放）
- **日期**: 2026-12-29
- **状态**: tofix（2026-12-29 开发方立单并修复完成，待审计方验收）

## 现象

Windows 验证机用 ASan 构建（`build.ps1 -D -A`）编译 stdlib 时（首次 import 原生模块后进程退出），ASan 报
new-delete-type-mismatch 并中止编译。决定性证据（完整符号化栈，摘自 ASan 构建日志）：

```
==10600==ERROR: AddressSanitizer: new-delete-type-mismatch on 0x12fb9b5a6c00 in thread T0:
  object passed to delete has wrong type:
  size of the allocated type:   456 bytes;
  size of the deallocated type: 304 bytes.
    #1 lang::vm::VM::~VM(void) <verify-tree>\lang\c\vm\vm.cc:704
allocated by thread T0 here:
    #1 lang::vm::VM::EnsureNativeModuleLoaded(...) <verify-tree>\lang\c\vm\core\ops\fused.cc:136
    #2 lang::vm::VM::InstImportNativeModule(__int64) ...
SUMMARY: AddressSanitizer: new-delete-type-mismatch <verify-tree>\lang\c\vm\vm.cc:704 in lang::vm::VM::~VM(void)
```

## 影响

`new ModuleApiState()`（456 字节）分配的拥有者结构，其首成员 `LangModuleApi api` 的地址由
`Public()` 返回并被 `NativeModuleEntry::api` 持有；`~VM` 与 `EmergencyReleaseAll` 对该内层指针
直接 `delete entry.api`，即以 `LangModuleApi`（304 字节）的静态类型释放 `ModuleApiState`
（456 字节）的分配。这是类型错配释放 UB：错误尺寸的 sized delete、跳过拥有者成员
（std::string/vector 等）的析构语义由具体实现决定。全部原生模块导入路径（dlopen 与内置模块两条）
都命中。

## 根因

`Public()` 返回 `&state->api`（首成员别名指针），`NativeModuleEntry` 只保存了这个视图指针，
两处释放点（vm.cc 的 EmergencyReleaseAll 与 ~VM 的 nativeModuleCache_ 遍历）把视图指针当
拥有者指针删除。模块 init 失败的错误路径（fused.cc 中 `delete moduleState`）反而一直是正确的，
说明释放本应对准拥有者类型。

## 修复方向（已实施）

释放点改用既有的 `ModuleApiState::From(entry.api)` 将视图指针还原为拥有者指针再 delete，
与 `new ModuleApiState` 的分配类型配对；两处释放点同步修改，并加注释说明别名关系。

## 验证

修复后同一 Windows 验证机重跑 ASan 构建（`build.ps1 -D -A`）：构建完整通过（含 stdlib 与
sample 编译步骤，此前在中止点），日志无 new-delete-type-mismatch、无 ABORTING；macOS 增量
构建 RC=0，原生模块导入（socket）与 os.popen 冒烟通过。

## 复现

Windows 验证机：

1. `powershell -File build.ps1 -D -A`（ASan 构建）
2. 继续 stdlib 编译步骤（任一 import 原生模块的 stdlib 模块触发导入，退出时析构）
3. 观察编译日志中的 `new-delete-type-mismatch ... vm.cc:704` 与编译中止
