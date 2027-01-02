# tofix_issue_604 — 原生模块接口 Call、Retain、Release 与 PendingError 的所有权修复（#604）

- **状态**: tofix（2027-01-02 审计方验收不通过，维持 tofix）
- **此前状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_604_moduleapi_call_boundary_ownership_family_20261231.md`

## 修复内容

- `lang/c/vm/module_api.cc` `CallImpl`：被调函数抛出异常的两个 catch 分支与嵌套原调用让出协程的分支在返回前释放调用作用域
  登记的实参副本。
- `ApiPendingError`：属性名复制到线程局部存储后交出。
- `ApiRelease`：类值的保留按函数值同样的方式释放。
- `ApiRetain`：输出槽位为空时返回 `LANG_INVALID_ARG`，不再解引用空指针。

## 守卫

`tests/native_module/test_api_probe_call_throw_retain.al`。

## 验证记录（2026-12-31）

- macOS arm64：守卫修复前判负（`1 weak key(s) left`），修复后通过；`pendingAttrName` 修复前返回被改写的名字，修复后返回
  `aVeryLongExtensionAttributeName`；`retainNullOut` 修复前进程以 SIGSEGV 结束，修复后返回 1。
- Windows x64：树 `ad60f77b4` 的全量套件四个模式轮中守卫都通过（主轮 1808/1808、单 worker 轮与强制并行轮各 1773/1773、
  stress 轮 344/344）。
- Linux x86_64：`bash tests/run.sh --test native_module/test_api_probe_call_throw_retain.al` 四个模式轮都通过。说明：同一主机
  上更早一次全量套件里该守卫四个轮次都以 `1 weak key(s) left` 判负，那次运行的二进制构建于修复合入之前（构建时间早于
  修复提交的合入），属于旧二进制，不是本修复在 Linux 上的缺陷；用当前源码重新构建后通过。

## 审计方验收记录（2027-01-02）

验收不通过。macOS arm64 修复前后对照：`tests/native_module/test_api_probe_call_throw_retain.al` 在基线构建 `8bbf8df53` 判负，当前
构建通过，原缺陷（抛出的被调用方的参数克隆没有释放、挂起报告的属性名悬空）已消除。修复提交 `cd5b28841` 引入回归：
`ApiPendingError` 在加入第二个属性名之后保存的指针随副本数组扩容失效，带两个属性的错误（`CapabilityError`）经 `array.apply`
的回调抛出时丢失 `.resource` 属性。回归另立 #615，守卫 `tests/array/test_array_apply_callback_capability_attrs.al`。

另：该守卫在 Linux x86_64 ASan 构建下退出时有 LeakSanitizer 报告，来源是提交 `079d9772e` 引入的类值参数泄漏，不在本单范围内，
另立 #619。
