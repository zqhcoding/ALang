# tofix_issue_326: `--permission --no-eval` 组合 fail-open

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_permission_no_eval_composition.al 直跑 PASS）
- **根因**: `lang/cli/main.cc` 的 `BuildPolicyBase` 无条件执行
  `policy.doorsOpen = args.noEval`。`doorsOpen` 在 `capability.cc` 里是「资源门全部
  提前放行」的短路位，第二个标志把显式 `--permission` 的整体默认拒绝翻成放行。
- **修复**:
  1. `lang/cli/options.h` 增 `capabilityGateRequested`：除 `--no-eval` 与预算/超时外的
     任何管控姿态选项都会置位。
  2. `ApplyCapabilityFlag`（`options.cc`）在统一返回点置位该标志，两个平台解析器共用
     同一绑定点。
  3. `BuildPolicyBase` 改为 `doorsOpen = args.noEval && !args.capabilityGateRequested`：
     `--no-eval` 单独使用时资源门保持开放；与 `--permission`、`--permission-audit`
     或任何 `--allow-*`/`--deny-*`/`--no-*` 叠加时，请求的门控保持开启，
     `--no-eval` 只追加 Eval 拒绝。
  4. `SPEC_zh.md` §20.4 与 `SPEC_en.md` §20.4 补组合语义一句。
- **守卫**: `tests/cli/test_permission_no_eval_composition.al`（原 RED，转绿），覆盖
  `--permission` 单用拒绝、`--permission --no-eval` 仍拒绝、`--no-eval` 单独放行
  三条契约。
- **额外手验**（临时脚本，不入库）:
  - `--no-eval`：两个路径都可读（资源门开放）。
  - `--allow-fs-read=/tmp/al326/x.txt --no-eval`：x 可读，y 抛 `CapabilityError`。
  - `--permission --no-eval`：两个路径都拒绝。
- **验证**: `bash tests/run.sh --fresh --only cli`：三轮 6 项，仅 #327/#328 两张仍为
  RED 的守卫失败；本单守卫全轮通过。
- **验收门槛**: 组合分支 `--permission --no-eval` 仍拒绝 fs.read；solo
  `--no-eval` 的资源门保持开放。
