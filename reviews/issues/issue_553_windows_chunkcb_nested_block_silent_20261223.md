# 553 — [http·中] Windows 套件轮下 chunkCb 嵌套阻塞守卫偶发静默放行（"no error at all"）

- **分类**: 原生模块（http 流式 / 嵌套阻塞守卫）/ Windows 平台
- **风险**: 中（守卫预设的契约是"嵌套阻塞必须抛明确的 RuntimeError"，静默放行意味着
  阻塞发生在投递线程上——正是该守卫要防的腐蚀形态的前脸）
- **日期**: 2026-12-23
- **状态**: open（开发方机制定位中；Windows 主机取证未完成）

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
