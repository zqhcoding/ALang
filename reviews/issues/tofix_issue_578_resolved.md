# tofix_issue_578: 新增 `--pack-dir`，按目录把文件连同子目录结构打进 payload

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（开发方修复完成，待审计方验收）
- **采纳**: 发现单的期望。`--pack-lib` 的行为保持不变，另增一个按目录打入的选项。
- **修复**: `lang/cli/options.h` 增加 `packDirs`；`options.cc` 在五处登记 `--pack-dir <DIR>`
  （取值的选项列表 `LongOptionTakesArg`、手写解析链 `ParseOptionWin`、选项表、帮助文字、
  `--help` 的选项说明），漏掉 `LongOptionTakesArg` 时空指针值会直接进入 `std::string`，
  第一次编译后的守卫因此崩溃，已补齐；`pack.cc` 在 `--pack-lib` 之后遍历每个 `--pack-dir`
  目录，用现有的 `CollectDirSources` 得到相对于目录的条目名，逐个经 `IsSafeEntryName` 校验后
  加入 payload，目录无法遍历或条目名不安全时打印目录或条目名并以失败退出；
  `PackApp` 增加 `extraDirs` 参数，`main.cc` 传入。`SPEC_en.md` 与 `SPEC_zh.md` 的选项表
  各加一行，打包示例各加一行。
- **验证**: `tests/cli/test_pack_dir_layout.al`（修复前退出码 1，修复后通过）；
  `bash tests/run.sh --only cli` 单工作轮与强制并行轮各 26/26 通过。
- **验收**: 待审计方回归

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_pack_dir_layout.al` 直跑通过；SPEC 中英文选项表同步。


## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_pack_dir_layout.al` 直跑通过；SPEC 中英文选项表同步。
