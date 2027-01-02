# issue_604: 原生模块接口 Call、Retain、Release 与 PendingError 的四处所有权缺陷

- **类别**: 运行时 / 原生模块接口（`lang/c/vm/module_api.cc` 的 `CallImpl`、`ApiRetain`、`ApiRelease`、`ApiPendingError`）
- **风险**: 中（`Call` 的被调函数抛出异常时，调用为实参建立的引用永不释放，实参对象在进程内永久存活；
  `PendingError` 交出的属性名指向已清空的存储；`Release` 不释放类值的保留；`Retain` 的输出槽位为空时解引用空指针）
- **日期**: 2026-12-31
- **状态**: tofix（2027-01-02 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-31 开发方审读发现并修复，待审计方验收）

## 现象（macOS arm64，release 构建）

守卫 `tests/native_module/test_api_probe_call_throw_retain.al` 在修复前判负：

```
AssertionError: the argument handed to a throwing callee must be collectable, 1 weak key(s) left
```

- 经 `api->Call` 调用一个抛出异常的 ALang 函数并传入一个对象实参后，该对象在所有 ALang 引用消失、帧存储被后续调用
  复用之后仍然存活，`gc.collect()` 之后弱键字典里的键没有被清除。
- 单独运行探测：`PendingError` 返回后读取 `attrNames[0]`，属性名长度超过小字符串缓冲时读到的是被改写的字节
  （`NAME=[` 之后是非属性名内容）；`Retain` 对函数值传入空的输出槽位时进程以 SIGSEGV 结束（退出码 139）。

## 根因

1. `CallImpl` 在调用的作用域内为每个实参建立副本（对象：`GcRef` 加原生持有登记；字符串与字节：堆缓冲；函数：引用克隆）。
   正常路径在作用域弹出前调用 `CleanupUnconsumedArgs` 释放这些副本；被调函数抛出异常的 catch 分支、以及嵌套原调用让出协程的
   分支都在该调用之前返回，而 `PopLangSlotScope` 只恢复外层作用域的登记表，不释放内层登记表中的引用。
2. `ApiPendingError` 把 `pendingErrorAttrs` 中属性名的 `c_str()` 指针放进交出的数组，随后 `ClearPendingError` 清空了这些字符串；
   名字较短时指针落在新构造字符串的内部缓冲里，较长时间指向已释放的堆块。
3. `ApiRetain` 把 `LANG_SLOT_CLASS` 与 `LANG_SLOT_FUNCTION` 同样处理为引用克隆，`ApiRelease` 的释放分支只有函数一种，
   类值的克隆与它持有的可调用对象引用在释放时泄漏。
4. `ApiRetain` 的函数与类分支在开头判空之后又无条件写入 `*out`，输出槽位为空指针时崩溃。

## 修复内容

- `CallImpl` 的两个 catch 分支与让出分支在返回前调用 `CleanupUnconsumedArgs(nullptr, 0)`。
- `ApiPendingError` 把属性名复制到线程局部存储，交出的指针指向这些副本。
- `ApiRelease` 的释放分支补上 `LANG_SLOT_CLASS`。
- `ApiRetain` 在建立克隆之前检查输出槽位，为空时返回 `LANG_INVALID_ARG`。

## 复现测试用例

`tests/native_module/test_api_probe_call_throw_retain.al`（探测函数 `callThrowing`、`pendingAttrName`、`raiseLongAttr`、
`retainRelease`、`retainNullOut` 在 `tests/native_module/api_probe_mod.cc`；修复前判负，修复后通过）。

## 验收标准

1. 守卫在三个平台上通过。
2. `tests/native_module` 类目在三个平台上通过，ASan 构建下没有新的报告。
