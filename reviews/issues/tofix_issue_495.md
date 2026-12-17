# tofix_issue_495 — 原生模块 C 接口重构为稳定的核心表与领域表

- **状态**: tofix（2026-12-17 开发方实施，按阶段提交，待审计方验收）
- **对应单**: `reviews/issues/issue_495_module_api_redesign_20261217.md`

## 修复记录

每个提交完成后追加一段，写明改动、迁移量和验证结果。尚未开始的阶段不记录。

### 结构与注册（实施顺序第 1 项，2026-12-17）

- 公开的 `LangModuleApi` 只剩 `structSize`、`version` 和 55 个函数指针，数据字段（虚拟机指针、
  命名空间、协程帧、恢复上下文、待抛错误）全部移入虚拟机私有的 `ModuleApiState`，下游不再
  见到这些字段。下游在使用前检查 `structSize` 是否匹配。
- 新增 `Receiver(api)` 与 `Module(api)` 取代命名空间对象字段；协程、调试、虚拟机环境三组入口
  分别收进 `LangCoroApi`、`LangDebugApi`、`LangVmApi`，核心表新增 `Coro`、`Debug`、`Vm` 三个
  取表入口，领域表同样以 `structSize` 开头。`SetResumeContext` 进入协程表，满足 http 模块在同
  一次调用里清除恢复上下文重新挂起的需求。协程入口沿用旧名，定名留到协程阶段。
- 注册方式改为 `LangFunctionReg` 数组加 `RegisterFunctions`：每个模块一张静态函数表，参数名
  数组随表上提为常量，运行期逐项注册，空名字与重名分别报错；旧的 `RegisterFunction` 从公开
  表删除。
- 迁移量：虚拟机侧 `module_api.cc`、`vm.h`、`call.cc`、`eval.cc`、`fused.cc`、`gc_destroy.cc`；
  15 个内置模块及 Windows 适配文件；`tests/native_module` 两个测试模块；`tests/ut/resume_free`
  的桩；`lang/lsp/gen_stubs.cc` 的录制桩（补上 `Receiver`/`Module` 的空上下文返回）。
  探测模块新增 `structSize` 匹配守卫。SPEC 中英文第 22 章同步改写（入口表、领域表、调用上下文、
  注册示例），AGENTS.md 的接口头规则同步更新。

## 验证记录（macOS arm64，2026-12-17）

- 全量增量构建与 `tests/native_module/build.sh` 通过（`-Wall -Werror`）。
- `bash tests/run.sh --fresh --only native_module,native,debug,sys,re,pty,os,http,socket,fs,time,
  json,math,array,signal,path,codec,lsp,eventloop,module,logging,module_dedup,safety,io
  --with-suites`：主轮 548/548（含 SPEC 450/450、C++ 单测与内存套件）、单 worker 轮 514/514、
  强制并行轮 513/513、压力轮 137/137，无跨轮不一致。
