# Issue #366: [api·中] DictIter 忽略停止请求；Dict/Set 遍历与 GetAttr/SetAttr 无容器锁；负 argc 崩溃形

- **分类**: 模块 API（迭代契约与并发）
- **风险**: 中（契约违背 + 并行模式竞态读已释放桶；负 argc 变巨型分配）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30，修复 + 守卫 `tests/native_module/test_native_module_iter_contract.al`；提交 `fix(api): honor module-api iteration and registration contracts`）

## 取证

- A/B：stash 修复后重建（旧二进制 + 旧 api_probe_mod），`output/bin/al tests/native_module/test_native_module_iter_contract.al` → `AssertionError: DictIter stop contract: expected 1 visited entry, got: 8`；恢复修复后同测试 PASS。
- 金丝雀（AL_GC_LEAKCANARY=1，遍历 + 注册守卫探针）：leak objects=0 components=0 danglingRoots=0。
- 焦点回归 `bash tests/run.sh --only native_module`（4 轮）全 PASS，含新守卫。
- 实现注记：ForEach 的 lambda 内先判 stop 再回调（stop 检查必须位于 lambda 开头，否则后续条目仍会先执行回调再判停止）；Dict/Set 臂 ContainerGuard 与 List 臂对齐；attrs 读写/注册写入与解释器同持 ContainerGuard；argc<0 在 CallFunction/SpawnFunctionCoro 提前 TypeError；RegisterFunctionN 空名与重名 RuntimeError；RegisterObjectMethodN 仅空名报错（重名守卫曾误伤每实例 `__finalize` 注册形态——socket/array 原生类逐实例注册即崩溃面——已在后续提交放宽，重名静默覆盖为既有契约）。

## 现象

1. `ApiDictIter` 的 `ForEach` 接收 void 返回型 std::function，回调返回非零仅退出 lambda 而非终止遍历（头文件契约"返回 0 继续，非零停止"被违背；List/Set 臂遵守）。
2. `ApiDictIter`/`ApiSetIter` 遍历容器存储无 `ContainerGuard`（List 臂有）：并行模式下跨 worker 变更（rehash/扩容）与遍历竞态 → 读已释放桶。`ApiGetAttr` 的 attrs 哈希 Find 与 `ApiSetAttr`/注册写入同样无锁（解释器对同路径持锁）。
3. `CallFunction`/`SpawnFunctionCoro`：`std::vector<Slot>(static_cast<size_t>(argc))`，argc=-1 包装为巨型长度抛 length_error（转 RuntimeError，崩溃形失败模式）。
4. `RegisterFunctionN`：`capFunc` 空名有守卫但 `InternName(name)` 无（空名指针解引用）；无重名守卫（静默覆盖）。

## 影响

原生模块按文档使用 DictIter 停止/并发遍历时行为错误或崩溃。

## 修复方向

ForEach 换可中止签名；Dict/Set 遍历与 attrs 读写补容器锁（固定顺序防死锁）；argc<0 提前 TypeError；Register* 空名/重名守卫。守卫：api_probe 增补四项。
