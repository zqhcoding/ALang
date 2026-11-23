# Issue #311 — [native_module/低·测试守卫修正] 方法帧 native 调用 15 参 repro 误诊：VM 交付正确，守卫期望值自身错误

- **分类**: 模块 API 参数协议 / 测试守卫修正
- **风险**: **低**（VM 与编译器经字节码层 + VM 边界日志双层实测确认无缺陷；修复仅落在测试守卫与探针加固上）
- **日期**: 2026-11-23
- **状态**: resolved（同会话修复并验证：`bash tests/run.sh --only native_module` 四轮 18/18 PASS，exit=0）

## 现象（实测）

原守卫 `tests/native_module/test_native_method_frame_args.al`（提交 ac6bad300 引入，红、exit=1）在
方法帧 15 参用例上失败于 **sum 断言**（实测 204，断言期望 120）。最初的缺陷报告将其解读为：

> 类方法帧内的 native 调用写满 15 个位置参数时，native 侧收到 argc=14 且 arg0 被第 15 参的值覆写
> （探针 sumArgs(1..14, 99) 返回 argc=14、sum=204 = 99 + 2 + … + 14）。

该形态与实测证据矛盾，不成立。

## 证据链（实测，逐条）

1. **断言通过顺序**：原守卫先跑 `c15["argc"] == 15`（**通过**），才在下一行 `c15["sum"] == 120` 失败
   （实测 204）。所报形态（argc=14）与第一条断言直接冲突。
2. **数学论证**：`Call15` 写入的参数是 `(1, 2, …, 14, 99)`，其精确 1:1 映射和 = `(1+…+14) + 99 = 105 + 99 = 204`，
   与实测值完全一致。任何"截断 + 覆写"形态都必然改变交付多重集的和（例如报告引用的
   `99 + 2 + … + 14` 实为 203 而非 204）；204 只能由完整多重集 {1..14, 99} 产生。
   报告中的 "204 = 99 + 2 + … + 14" 本身算术不成立，属于对 204≠120 的误读。
3. **字节码层**（解码 `.alc` 缓存、对照 `bytecode_cache.cc` 序列化格式逐条核对）：
   - 方法帧 `FrameProbe::Call15`：`LoadGlobal(probe)` + 15×`LoadConst` + `CallMethodImm offset=0x0F000000`
     （**args=15**，constIdx 指向 'sumArgs'）；`Call14` → args=14。编译期 arg-count 无误。
   - 顶层 `probe.sumArgs(1..15)`：`LoadLocalCallMethodImm args=15 local=<probe>`。
4. **VM 边界日志**（`AL_LOG_MODULES=ops:debug`，call.cc 内 `NATIVE-CALL>` 站点，按执行顺序）：

   ```
   NATIVE-CALL> CallMethod name=sumArgs argc=15    （顶层）
   NATIVE-CALL> CallMethod name=sumArgs argc=14    （方法帧 Call14）
   NATIVE-CALL> CallMethod name=sumArgs argc=15    （方法帧 Call15）
   ```

   VM 在每个调用点按写入参数个数正确组装，无截断。
5. **加固矩阵复验**：探针新增 `weightedSumArgs`（`Σ(1 基位置 × int 值)`，任意换序/移位/覆写都会改变
   加权和而普通和不变），守卫覆盖 **14/15/16/20/32 参 × 方法帧/顶层 × 尾部字面量/`this._flag` 属性**。
   全部断言通过，VM 边界日志依次 `argc=15/15/14/15/15/15/16/20/32/32`。

## 根因方向

测试守卫的期望值错误：方法帧用例 `Call15` 写入 `(1..14, 99)`，期望却复制自顶层用例
`sumArgs(1..15) → 120`。`204 ≠ 120` 被（连同一次算术失误）误读为 VM 截断 + arg0 覆写。
"fix the implementation, NOT the test" 的约束在此属合法例外——实现正确，期望与其自身写入的
参数在数学上不符。

## 影响

- 无 VM/编译器缺陷；报告所述 C2 阻断不成立。
- 原始触发源为外部宿主应用（`aui_bigfile.scanLineIndex` 增至 15 参后方法帧调用触发自身 arity 守卫），
  不在本仓库。该触发需在宿主侧以**全新 `.alc` 缓存**复验后方可作为独立 VM 缺陷立案；
  首要排查方向：宿主侧过期 `.alc` 缓存遮蔽新签名、或实际传入参数值与守卫期望不符。

## 修复

- `tests/native_module/test_native_method_frame_args.al`：期望值修正（204），头注释重写，
  新增顺序保真矩阵（`weightedSumArgs` + 14/15/16/20/32 参矩阵）。
- `tests/native_module/api_probe_mod.cc`：新增 `ProbeWeightedSumArgs`（注册名 `weightedSumArgs`，
  camelCase 合规），`sumArgs` 保持不变。
- VM、编译器、运行时零改动。

## 复现命令（中性路径）

- 修复前形态（旧版守卫，exit=1）：`cd tests/native_module && <repo>/output/bin/al test_native_method_frame_args.al`
- 修复后守卫（exit=0）：`bash tests/run.sh --only native_module`
- VM 边界证据：`AL_LOG_LEVEL=debug AL_LOG_MODULES=ops:debug <repo>/output/bin/al tests/native_module/test_native_method_frame_args.al`

## 备注

- 仓库工单编号存在历史重复（两个 issue_300 并存）；本工单取下一个空闲号 311。
- 相关编号空间勘误不属本工单范围，未做改动。
