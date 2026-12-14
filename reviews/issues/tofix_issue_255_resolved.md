# tofix_issue_255: 打包程序 --version 与其他终结动作组合时静默以 --version 获胜

- **状态**: tofix（2026-11-02 修复合入主干，待审计方验收）
- **登记日期**: 2026-11-02（原立为 #253，同日编号冲突，改为 #255）
- **关联**: `issue_255_packed_version_exclusivity_20261102.md`；e2e 覆盖 `tests/ut/cli/test_self_extract.cc`

## 定论

SPEC §17.5（双语一致）声明 `--install`/`--uninstall`/`--version` 三个终结动作
互斥。`GetOptionsSfx` 只强制了两类排斥：`--install`↔`--uninstall`、终结动作↔
其他参数。`--version` 与另一个终结动作成对出现时，会静默按 `--version` 处理
（`app --version --install` 打印版本并退出 0，既不报错也不安装）。

## 修复

`lang/cli/options.cc` `GetOptionsSfx`：对终结动作计数（install/uninstall/version
三个布尔值求和），>1 即报
`--install/--uninstall/--version are mutually exclusive` 并 exit 1。这取代了原来
只检查 install/uninstall 单对互斥的做法，三对组合全部覆盖。

## 验证

- e2e（tests/ut/cli/test_self_extract.cc）：`--version --install`、
  `--version --uninstall` 两个组合分别断言 rc != 0 且输出含 "mutually
  exclusive"；原 `--install --uninstall`/`--version extra` 排斥项不回归；
- UT 直跑 `ALL lang::sfx self-extract tests passed`（rc=0）。
