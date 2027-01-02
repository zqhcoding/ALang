# issue_609: Code 上的运行时缓存由工作线程无同步发布

- **类别**: 运行时 / 并发（`lang/c/compiler/compiler.h` 中 `Code` 的 `cachedPlainMethodClosure`、`cachedClosure`、
  `cachedClassInitVars`、`finalizeMethodIndex_`、`equalsMethodIndex_`；写入点在 `lang/c/vm/core/ops/call.cc` 的
  `InstDefineFunc` 与继承方法调用、`lang/c/vm/core/ops/attr.cc` 的 `CallPropertyAccessor` 与 `ResolveFinalizer`、
  `lang/c/vm/core/ops/class_ops.cc` 的 `BuildClassInitVarsCache`）
- **风险**: 中（M:N 调度下两个 worker 同时首次触达同一个 `Code` 的缓存：一个 worker 还在填充对象，另一个 worker 已经读到
  指针并读取它的字段或对它 `retain()`；ThreadSanitizer 在 x86_64 上报告为数据竞争，弱内存序的平台上字段写入不保证先于
  指针可见；`cachedPlainMethodClosure` 的换模块分支在工作线程上释放旧条目，与读到旧指针尚未 `retain()` 的 worker 之间没有
  同步）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方在 Linux 构建主机的 ThreadSanitizer 轮发现并修复，待审计方验收）

## 现象

Linux 构建主机（x86_64，gcc 12，`build.sh -T`），树 `ad60f77b4`（修复前），`AL_CO_MN=2`，守卫
`tests/class/test_class_shared_cache_parallel_first_use.al` 连续运行 5 次，每次退出码 66，各报告 3 到 4 个数据竞争。
五个运行合计的报告位置：

- `lang/c/vm/core/ops/call.cc:1324`（`InstDefineFunc` 读取 `cachedPlainMethodClosure`）5 次；
- `lang/c/vm/core/ops/call.cc:1325`（读取 `cached->module`）5 次；
- `std::__atomic_base<int>::fetch_add`（对同一对象的 `retain()`）5 次；
- `lang/c/vm/core/ops/attr.cc:2552`（`ResolveFinalizer` 读取终结器方法下标缓存）1 次。

第一次运行中第一份报告的读写双方：线程 T3 在 `call.cc:1325` 读取一个 48 字节的 `CallableExt` 的字段，线程 T5 在
`call.cc:1331` 写同一对象的字段；该对象由 T5 在 `call.cc:1331` 分配，T3 读到的是 T5 尚未填完的对象。

同一主机上结构相同的探针（8 个 worker 同时实例化两个类、调用继承方法、定义普通嵌套函数）运行 15 次，合计 57 个报告，
除上述位置外还命中 `call.cc:1342`（`InstDefineFunc` 发布指针）、`call.cc:2538`（继承方法调用读取 `cachedClosure`，
另有 `std::_Hashtable` 的并发插入与遍历）各 4 次。

## 影响

- 已发布的闭包、闭包映射或类初始化快照可能被另一个 worker 在填充完成之前读取：`module`、`codeIndex` 或映射内容读到
  过期值，结果是一次错误的调用目标或错误的名称解析；x86_64 上没有观察到错误结果，arm64 上发布顺序没有保证。
- `cachedPlainMethodClosure` 在帧模块与缓存条目模块不同时释放旧条目并覆盖指针；并发读到旧指针的 worker 随后对已释放的
  对象 `retain()`。
- ThreadSanitizer 构建下这些路径一旦被并行首次触达就报告竞争，TSan 轮以退出码 66 判负。

## 根因方向

五个字段都是首次使用时惰性填充、之后只读的缓存，写入与读取都是普通读写，没有原子操作、锁或发布协议；
`finalizeMethodIndex_` 的注释按"对齐的 64 位写入是良性竞争"处理，ThreadSanitizer 与 C++ 内存模型都不这样认定。

## 复现命令

```
bash build.sh -T
AL_CO_MN=2 TSAN_OPTIONS=halt_on_error=0 output/bin/al tests/class/test_class_shared_cache_parallel_first_use.al; echo $?
```

修复前退出码 66 且输出含 `WARNING: ThreadSanitizer: data race`；修复后退出码 0 且没有报告。

## 验收标准

- 守卫在 ThreadSanitizer 构建下用 `AL_CO_MN=2` 连续 5 次退出码 0、没有 ThreadSanitizer 报告。
- `tests/class`、`tests/jit`、`tests/native_module`、`tests/gc` 类目通过；基准 `benchmark/run.sh --al-only --c-only` 中
  `class_instantiate` 与方法调用相关行不回退。
