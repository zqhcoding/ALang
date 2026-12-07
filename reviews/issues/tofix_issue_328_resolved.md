# tofix_issue_328: --allow-* 无值授权形态

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_allow_flag_value_optional.al 直跑 PASS（SPEC 对齐定案））
- **根因**: `--help` 的 10 个取值授权选项写「repeatable; no PATH = all」，但解析器按
  必选值处理。`al --permission --allow-fs-read script.al` 把脚本路径当成 PATH 值，
  脚本不执行且没有提示。SPEC §19.8/§20.11 早已文档化「值必填、空值 `--allow-fs=`
  表示整域」，帮助文案与 SPEC 分叉。
- **定案**: 采用方案 b。保持两个平台解析器的必选值语义，帮助文案对齐 SPEC：值必填，
  整域放行写空值形式。
- **修复**:
  1. `lang/cli/options.cc` 的 argp 帮助表把 10 个授权选项从「no PATH/HOST/VAR/MOD =
     all」改为「empty value = all」。
  2. `tests/cli/test_allow_flag_value_optional.al` 按定案方向更新契约：断言
     `--permission --allow-fs-read= child.al` 授予整域并运行脚本；反向断言空格形态
     `--allow-fs-read child.al` 把脚本路径吸收为值、脚本不执行。该守卫原先钉住的是
     SPEC 未文档化的空格形态，本次随定案同步。
- **验证**:
  - 守卫直跑 rc=0。
  - `bash tests/run.sh --fresh --only cli`：三轮 6/6 全绿。
  - 手验 `--help` 输出：10 个授权选项显示「empty value = all」。
- **验收门槛**: `--help`、SPEC、实际解析行为三方一致；空值形式授予整域，空格形态
  不再被宣传为可用。
