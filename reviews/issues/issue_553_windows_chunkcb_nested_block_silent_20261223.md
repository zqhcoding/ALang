# 553 — [http·中] Windows 套件轮下 chunkCb 嵌套阻塞守卫偶发静默放行（"no error at all"）

- **分类**: 原生模块（http 流式 / 嵌套阻塞守卫）/ Windows 平台
- **风险**: 中（守卫预设的契约是"嵌套阻塞必须抛明确的 RuntimeError"，静默放行意味着
  阻塞发生在投递线程上——正是该守卫要防的腐蚀形态的前脸）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 修复已落库，等待审计方验收）

## 观测行为（实测）

`tests/http/test_http_post_chunkcb_nested_block.al` 场景 2（chunkCb 内 `time.sleep(0.005)`
必须抛 "nested native call" RuntimeError）在 Windows 套件轮下偶发不抛错：

- 2026-12-22 diag13 全量轮（28e2e87b0）：主轮 FAIL（"observed: no error at all"）。
- 2026-12-23 复验轮（1daa0bdf8）：主轮 PASS，Single-Worker / Forced-Parallel / Stress
  三轮 FAIL（同一 "no error at all" 形态）。
- Windows 主机独立直跑：5/5 PASS；冷缓存 6/6 PASS。
- macOS（各形态多轮）与 Linux：零失败。

判定依据是测试的观察分支：`sleepErr == ""` → "no error at all (the nested block was
silently allowed)"，即 time.sleep 在回调内**没有**走 park 拒绝路径。

## 机制定位（读码 + 路径穷举）

回调唯一调用点是流式 resume 排空循环（http_adapter.cc:723，`api->Call`），其内嵌套
执行走 CallFunctionAndReturn（eval.cc:207 的 `++E().nestedNativeDepth_`），Park 的
嵌套检查（module_api.cc:1462）在 depth>0 时返回 LANG_EXCEPTION_PENDING——这条链在
任意线程上都应拒绝。time.sleep 能"无错返回"的分支只有两条：

1. `Frame(api) == nullptr` 的同步回退（time_adapter.cc:165，`sleep_for` 后直接返回）——
   回调所在执行器上没有绑定协程帧时走这里，**阻塞发生在投递线程上且无任何报告**。
2. `secs == 0.0` 短路（本场景 0.005s 不适用）。

主轮与并行轮的判定翻转说明分支选择依赖投递时序：假说为 Windows 的流式唤醒投递让
resume 切片在未绑定协程帧的执行器上运行（或唤醒先于 park 使 Frame 短暂为空），回调里的
sleep 因此落入同步回退。macOS/Linux 的投递线程始终绑定帧，同步回退不可达。

## 影响面

静默放行意味着嵌套阻塞真的发生在投递线程上——阻塞事件循环/工作线程正是场景 1-2 要
杜绝的腐蚀前提；守卫在该形态下失去报告能力。

## 根因方向与下探

1. Windows 主机在套件环境下（AL_CO_MN=0 与并行池两种）跑场景 2 的独立探针，插桩
   TimeSleep 的分支选择（Frame 是否为空、E().nestedNativeDepth_ 读数），确认走同步回退
   的执行器与时机。
2. 若确认为投递线程未绑定帧：修法候选是在流式 resume 的切片执行路径上保证帧绑定（与
   macOS/Linux 一致），或让同步回退在 VM 处于嵌套原生调用时改为按拒绝路径报告——
   前者治本，后者需要模块 API 暴露嵌套深度（领域表追加）。
3. 套件相关性（独立直跑不可复现）指向 .alc 缓存复用或长跑后的 JIT 适应度差异，插桩时
   一并记录回调是否 JIT 编译。

## 复现命令（Windows 主机）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1 -only http -fresh
# 场景 2 在部分轮次报 "observed: no error at all"；独立直跑同一文件必 PASS
```

## 取证插桩（2026-12-23，开发方）

为下探第 1 步落库两条诊断输出（均走 stderr，任何套件轮的测试日志都可直接检索）：

- `TimeSleep`（`modules/time/time_adapter.cc`）同步回退分支（`Frame == nullptr` 且时长大于 0）在
  `sleep_for` 前输出 `[SLEEP-DIAG] sync fallback: secs=... thread=...`——该分支即静默放行的唯一
  候选路径，逐次记录命中线程。
- 流式 resume 排空循环（`modules/http/http_adapter.cc`）每次调用 chunkCb 前输出
  `[CHUNKCB-DIAG] call: frame=... thread=...`——记录回调到达时的帧绑定与执行线程，与上一条对齐。

macOS 侧 gc+http 聚焦套件七轮全绿且两条诊断零命中（macOS 的回调始终绑定帧，同步回退不可达，
与 tickets 现象记录一致）。Windows 主机套件轮的日志将给出分支命中证据。

### 假说 1 证伪与插桩升级（2026-12-23，a34e2151a 轮日志）

Windows 主机 a34e2151a 全量轮（TESTS_RC=1，chunkcb 主/单worker/stress 三轮 FAIL）的诊断行取证：

- `[SLEEP-DIAG]`（同步回退分支）**全程零命中**——假说 1（投递线程无帧走同步回退）证伪。
- `[CHUNKCB-DIAG]` 369 行，回调到达时帧**非空**且线程恒定。

据此机制分析收窄：time.sleep 的协程定时器路径必经 `ApiPark`（module_api.cc），其三分支为
resume 吸收（resumeContext 非空时直接返回"已恢复"，**不查嵌套深度、不设 pending**）、
嵌套拒绝（depth>0 设 pending 返回 LANG_EXCEPTION_PENDING）、首次 park。静默放行的唯一
无 pending 出口是 resume 吸收分支；嵌套拒绝生效但报错丢失是另一候选（ApiCall 入口的
ClearPendingError 会清掉上一个回调暂存在 http apiState 上的报错，最后一个回调的报错
本应经 http.post 边界浮出——该链路是否在 Windows 断裂待证）。

新增指纹（已落库）：`ApiPark` resume 分支在 depth>0 时打
`[PARK-DIAG] resume branch absorbed a nested park`（荒谬态吸收），拒绝分支打
`[PARK-DIAG] refuse`。macOS 本机对照：41 次 refuse（depth=1）、0 次 resume 吸收、测试
6/6 通过。Windows 下一轮的指纹将区分两个候选：有 refuse 无报错=报错丢失；有 resume
吸收=resumeContext 泄漏。

## 修复记录（2026-12-23，开发方）

根因定论：drain 循环违反嵌套调用 pending 契约——回调抛出的异常被边界暂存为本模块
apiState 的 pending 报告并返回 void 槽，drain 不检查不消费，报错只能靠时序运气浮出；
Windows 的投递时序在最后一个报错回调后必然还有一次再入清空暂存，`http.post` 正常返回。
修复：drain 在每次回调调用后检查 void 结果槽（SPEC 形态 `n(chunk) -> bool`，void 即回调
未返回决策），按 bool-false 同型收尾并直接返回，pending 报告原样保留到 `http.post` 的
原生调用边界逐字上抛——裸抛值的 payload 身份保持（`return_corruption` 守卫的
"catch-body rethrow escapes" 场景同链修复：`"second:first"` 原样逃逸）。取证插桩
（[SLEEP-DIAG]/[PARK-DIAG]/[CHUNKCB-DIAG]）随修复移除。

验收：nested_block / return_corruption / wg_wait_refusal / callback_internal_catch 四
守卫直跑全过；macOS http+exception 聚焦套件三模式 87/87 × 3 + stress 61/61 全绿。

状态改为 tofix：修复已落库，等待审计方验收。
