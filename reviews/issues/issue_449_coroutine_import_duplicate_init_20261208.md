# 449 — [module/import·高] 函数内 import 在两个协程执行同一导入点时重复初始化模块

## 分类
模块 / 运行时去重 / 协程

## 风险
高：模块顶层副作用重复执行（计数、注册、打开资源），且不同协程绑定到不同的模块命名空间实例；后续导入落在哪个实例上取决于完成顺序，行为非确定。

## 日期
2026-12-08

## 状态
resolved（2026-12-08 会话内修复并验证，修复记录见文末）

## 观测行为（实测）

复现入口：`import` 写在函数体内，两个协程执行同一个函数（即同一导入点）。模块顶层持有可变列表，函数内 import 后向其追加。

诊断脚本（主验证，`identity.al`，模块 `mylib.al` 顶层 `visitors = []` + `Visit(tag)` 追加并返回）：

```al
function Go(tag) {
    import mylib
    mylib.Visit(tag)
    return mylib.visitors
}
c1 = co Go("a")
c2 = co Go("b")
l1 = c1.result
l2 = c2.result
import mylib
<: "c1=" + str(l1)
<: "c2=" + str(l2)
<: "main=" + str(mylib.visitors)
```

输出（确定性，多次重跑一致）：

```
c1=[a]c2=[b]main=[a]
```

- c1 与 c2 看到两个不同的 `visitors` 列表 —— 模块被初始化了两次；
- 主线程随后的顶层 `import mylib` 绑定到了 c1 的实例（缓存竞态的最后写入者语义）。

对照组（均单实例，行为正确）：

| 形状 | 结果 |
|---|---|
| 两个协程函数内 import，主线程不导入（先前探针） | 2,2（共享） |
| 单协程 + 同步调用混用（任一顺序） | [sync, coro] / [coro, sync]（共享） |
| 主线程顶层 import 在 spawn 之前 + 协程内函数 import | 2:[MAIN, a]（共享） |
| **两个协程执行同一函数内 import**（有无 yield 均可复现，`time.sleep` 移除后仍复现） | **c1=[a] c2=[b]（分裂）** |

注意：分裂不依赖交错 —— 无任何 sleep/让出时同样分裂；c1 的导入（含模块体执行完毕）先于 c2 的导入语句开始，仍产生第二个实例。

## 机理（已核对源码）

1. `lang/c/vm/core/import.cc` `InstImportModule`：全局 `moduleRegistry_`（名字 → 代码索引）在代码装载时即写入（compile-from-source 路径在 `LoadModuleCodes` 尾部 `moduleRegistry_[moduleName] = baseIdx`，import.cc:360；复用路径在 import.cc:160）。命名空间缓存 `moduleCache_` 则要等模块体帧执行完毕才写入（`lang/c/vm/core/coro/slice.cc:1514-1517`，`frame_->cacheModule` 为真时）。
2. 第二个导入落在"已注册、体未完成"窗口内时：registry 命中（import.cc:83-86）→ `InitImportedModule` → `moduleCache_` 未命中（import.cc:233-240）→ 走"新命名空间 + 再次 PushFrame 执行模块体"路径（import.cc:242-270）。没有任何等待/合并逻辑，模块体被执行两次，两次各自持有独立命名空间，完成时先后覆盖 `moduleCache_`。
3. 整个指令在 `moduleImportMutex_` 下串行（import.cc:72），但锁只护到指令返回 —— 模块体的执行在锁外，这正是窗口的来源；注释也明确"The module body itself runs AFTER this function returns"。

## 影响

- 模块顶层副作用重放：计数器、注册表、文件句柄、监听器等都会翻倍。
- 同一模块在不同协程上下文里是不同对象，跨协程"共享状态"语义静默失效，且无任何告警。
- 后续顶层导入绑定到哪个实例取决于完成顺序，程序行为非确定。

## 根因方向

对"registry 命中但 namespace 缓存未命中"的导入建立在途初始化（in-flight）追踪：在 `moduleImportMutex_` 下登记 pending（moduleCodeIndex → 等待队列或一次性完成标记），模块体帧完成写 `moduleCache_` 时唤醒等待者并复用缓存命名空间；等待者协程挂起而非重复 PushFrame。备选：把模块体执行纳入与导入相同的互斥域（代价是导入期间长时间持锁，需评估与调度器的交互）。修复后按本票诊断脚本补单实例守卫（两个协程绑定同一实例、顶层副作用恰好一次）。

## 复现命令

在仓库检出根目录（`<checkout>`），解释器路径以 `AL_BIN` 环境变量传入或默认 `output/bin/al`：

```bash
mkdir -p /tmp/alang_issue_449 && cd /tmp/alang_issue_449
printf 'visitors = []\nfunction Visit(t) {\n    visitors.append(t)\n    return len(visitors)\n}\n' > mylib.al
cat > identity.al <<'EOF'
function Go(tag) {
    import mylib
    mylib.Visit(tag)
    return mylib.visitors
}
c1 = co Go("a")
c2 = co Go("b")
l1 = c1.result
l2 = c2.result
import mylib
<: "c1=" + str(l1)
<: "c2=" + str(l2)
<: "main=" + str(mylib.visitors)
EOF
"${AL_BIN:-<checkout>/output/bin/al}" identity.al
# 期望（单实例契约）：c1=[a, b]（或含序差异的共享列表）、c2 同列表、main 同列表
# 实测：c1=[a] c2=[b] main=[a] —— 两个实例
```

## 修复记录（2026-12-08）

- **方案**：在途初始化追踪 + 等待者停车。`InstImportModule` 在 moduleImportMutex_ 下检查 registry 命中、命名空间缓存未写且 `moduleInitPending_[codeIndex] > 0`（有模块体正在执行）时，把当前协程登记进 `moduleInitWaiters_` 后 `CoroBlock` 停车；模块体帧退役（正常完成或失败 unwind，slice/eval 三个退役点 + PopFrame 失败分支统一走 `RetireModuleInit`）递减 pending 并唤醒全部等待者，等待者恢复后重执行该导入指令，落缓存命中或 failedModuleNames_ 报错。停车前必须自行回卷 pc 到导入指令——retryPc 仅作诊断，普通指令的 yield 无人代为回卷（内建的回卷在 intrinsic 调用层）。
- **关键修正**：停车条件必须含 pending>0。静态导入在引导期由 PreLoadModules 预注册进 registry，首个执行的导入若无条件停车将死锁（无人会退役）；pending=0 的 registry 命中是初始化器导入完成后的既定形状，保持原语义由该导入自行执行模块体。主上下文（无协程可停）命中在途窗口改为抛 RuntimeError，与阻塞式 channel send 同契约。
- **验证**：identity 探针（两协程同导入点）修复前 c1=[a] c2=[b] main=[a] 确定性分裂，修复后 5× 全部 c1=[a, b] c2=[a, b] main=[a, b]；六形状探针（同步混用/顶层先导入/单协程）语义不变 5× 稳定；守卫 `tests/module/test_module_concurrent_import.al`（fixture 体内睡眠钉住在途窗口，断言 body 恰好一次运行 + 三方同列表）5× 绿；module/module_dedup/coroutine/cache/class/functions 聚焦双轮 380 中 379/380——唯一失败 `coroutine/test_co_stdin_cancel_parked.al` 为 `sleep 8 |` 喂 stdin 的时序敏感 flake（直跑 6 中 1 失败、聚焦双轮全绿），与本修复无关，coroutine 门禁重开后暴露，另案观察。
