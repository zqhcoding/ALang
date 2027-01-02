# tofix_issue_609 — Code 上的运行时缓存改为原子发布（#609）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_609_code_runtime_cache_unsynchronized_publication_20261231.md`

## 修复内容

- `lang/c/compiler/compiler.h` 新增两个小类型。`PublishedPtr` 封装一个原子指针：`Load` 是获取读取，`Publish` 在槽位仍为空时
  用比较交换写入第一个完整对象并返回是否写入成功，`Exchange` 取出旧指针并写入新指针；复制得到空槽位（条目由发布它的
  `Code` 独自释放），移动把指针移交出去。`PublishedIndex` 封装一个原子下标，`Store` 是释放写入，`Load` 是获取读取。
- `Code::cachedPlainMethodClosure`、`cachedClosure`、`cachedClassInitVars` 改为 `PublishedPtr`，
  `finalizeMethodIndex_`、`equalsMethodIndex_` 改为 `PublishedIndex`。
- `InstDefineFunc`：先获取读取缓存；缓存为空时构造闭包并用 `Publish` 发布，发布成功的闭包为缓存多持有一个引用，发布失败的
  闭包只服务于本次压栈的槽位；缓存条目的模块与当前帧模块不同时不再替换缓存，而是为本次压栈构造一个不入缓存的闭包。
  发布过的条目只在线程停止后由 `~VM` 与退出清理释放，工作线程读到指针之后 `retain()` 不会再与释放并发。
- `CallPropertyAccessor`、继承方法调用的闭包映射、`BuildClassInitVarsCache`：构造完整对象后 `Publish`，发布失败时销毁自己
  构造的对象并改用已发布的那个。
- `ResolveFinalizer`、`ObjectHasEquals`、`ObjectEquals`：缓存的读写改为 `PublishedIndex` 的 `Load` 与 `Store`。
- GC 根遍历（`gc_root_walk.h`、`gc_roots.cc`）与退出清理（`vm.cc` 两处）按新接口读取与清空。

## 守卫

`tests/class/test_class_shared_cache_parallel_first_use.al`：8 个 worker 在同一时刻开始实例化两个类、调用继承方法、
定义普通嵌套函数并丢弃带方法形式 `__finalize` 的实例，主协程在 worker 运行期间请求回收。断言各 worker 的返回值之和与
终结器运行次数。release 构建下它固定通过；ThreadSanitizer 构建下它是竞争的复现用例。

## 验证记录（2026-12-31）

- Linux x86_64 构建主机，ThreadSanitizer 构建，`AL_CO_MN=2`，守卫 `tests/class/test_class_shared_cache_parallel_first_use.al`：
  修复前（树 `ad60f77b4`）连续 5 次退出码 66，每次 3 到 4 个报告；修复后连续 5 次退出码 0，没有报告。同一构建下
  `tests/dict/test_dict_observer_gc_barrier.al` 修复前退出码 66（3 个报告，位置是 `InstDefineFunc`），修复后退出码 0；
  `tests/basic/test_int64_boxing_boundary.al` 在 `AL_CO_MN=2` 下 3 次退出码 0。
- macOS arm64 release：`class`、`jit`、`native_module`、`functions`、`gc`、`dict`、`error`、`builtin` 八个类目四轮各
  554/554、554/554、554/554、36/36，GC 压力、cycle、full 三个模式轮各 92/92；全量套件七个模式轮全部通过
  （1813、1775、1774、345、95、95、95，SPEC 476/476）。ASan 构建：`native_module`、`gc`、`class`、
  `coroutine`、`jit` 默认轮 497/497，GC cycle 与 full 模式轮各 92/92。
- Linux x86_64 release：全量套件七个模式轮全部通过（1812、1775、1774、345、95、95、95，SPEC 476/476）。
- Windows x64 release：守卫在主轮、单 worker 轮、强制并行轮都通过，三个模式轮 SPEC 476/476，主轮 1809/1809、单 worker 轮
  1774/1774。强制并行轮 1773/1774、stress 轮 343/344，各有一个判负不是本修复引入的：`coroutine/test_co_intrinsic_direct.al`
  是守卫自身的前提问题（#610，不含本修复的构建在同样环境下同样判负）；`codec/test_codec_raw_invalid_family.al` 在 stress
  环境直跑 8 次判负 1 次（子进程的 `readRaw(4)` 没有读到数据），同形状的探针 600 次没有复现，原因没有定位。
- 守卫在 release 构建下以默认、`AL_CO_MN=0`、`AL_CO_MN=2`、stress 调度、`AL_GC_MODE=cycle`、`AL_GC_MODE=full`
  六种环境各运行 4 次，全部通过。
- macOS arm64 `benchmark/run.sh --al-only --c-only`：`class_instantiate` 385 ms、`inherit_call` 8 ms，与基线表的
  350 ms、7 ms 在同一波动范围内（同一轮 `dict_get_set` 425 ms 对基线 386 ms）。

## 审计方验收记录（2027-01-02）

Linux x86_64 ThreadSanitizer 构建修复前后对照：把 `lang/`、`modules/`、`py/` 换回提交 `ad60f77b4`（原子发布修复之前）并构建后，
`tests/class/test_class_shared_cache_parallel_first_use.al` 三次运行都以退出码 66 结束并各有 4 份数据竞争报告；当前版本五次运行
退出码 0、零报告。同一构建上 `tests/dict/test_dict_observer_gc_barrier.al` 三次、`tests/basic/test_int64_boxing_boundary.al` 三次、
压力调度环境下 `test_gc_closure_container_churn.al`、`test_co_mutex_atomic_contract.al`、`test_channel_select_fifo_deadline.al` 各一次，
全部零报告。
