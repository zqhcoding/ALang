# tofix_issue_327: AL_OPTIONS 预算选项自断

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_al_options_budget_flags.al 直跑 PASS）
- **根因**: `kControlOptionNames` 与拒绝文案把 `--max-*`、`--capability-scan` 列为
  可接受，但 `ApplyCapabilityFlag` 没有对应分支。环境变量里出现预算选项时先通过
  白名单，再在绑定点落空，报“only accepts control options”并 exit(1)，宿主注入预算
  会让每次解释器调用在脚本运行前中断。`--capability-scan` 是 `main` 在参数解析前
  特判的顶层扫描模式，环境通道本身无法触发。
- **修复**（`lang/cli/options.cc`）:
  1. `ApplyCapabilityFlag` 增加 `max-heap` / `max-output-bytes` / `max-fs-bytes` /
     `max-coroutines` 分支，与命令行同一绑定点应用；预算不置 `capabilityEnabled`。
  2. argp 的 `kCapabilityKeys` 增加四个预算键，删除 argp switch 与 Windows 手写
     解析器中的重复分支，白名单、应用函数、错误文案三者一致。
  3. 从 `kControlOptionNames` 与拒绝文案移除 `--capability-scan`。
  4. `AL_OPTIONS` 的预算选项要求带值；裸 `--max-heap` 报
     “AL_OPTIONS budget option needs a value”。
  5. `SPEC_zh.md` §20.11 与 `SPEC_en.md` §20.11 补 `AL_OPTIONS` 接受面、预算必须
     带值、`--capability-scan` 不能经该变量设置。SPEC_en 原先缺这一段。
- **守卫**:
  - `tests/cli/test_al_options_budget_flags.al`（原 RED，转绿）。
  - `tests/cli/test_al_options_env.al` 增两臂：`--max-output-bytes` 正常执行；
    `--capability-scan` 被拒且不运行脚本。
- **验证**:
  - 两张守卫直跑 rc=0。
  - 手验：`AL_OPTIONS=--max-heap=1073741824` 正常执行；`AL_OPTIONS=--capability-scan`
    rc=1 且消息为“only accepts control options”；裸 `--max-heap` rc=1 并提示需要值。
  - `bash tests/run.sh --fresh --only cli`：三轮 6 项，仅 #328 的 RED 守卫失败。
  - Windows 构建主机（x64/MSVC）：守卫直跑 PASS（守卫的静默重定向由 `/dev/null`
    改为平台 `DEVNULL`，使 Windows 臂可执行）。
- **验收门槛**: 白名单内每个名字都可经 AL_OPTIONS 应用；预算选项正常执行；
  `--capability-scan` 明确拒绝。
