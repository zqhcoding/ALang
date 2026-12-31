# tofix_issue_603 — 打包入口守卫把受治理分支的自解压缓存指向临时目录（#603）

- **状态**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_603_pack_entry_guard_sfx_cache_in_cwd_20261231.md`

## 修复内容

`tests/cli/test_pack_entry_policy.al`：受治理分支运行前把 `AL_SFX_CACHE_DIR` 指向单独创建的临时目录，父夹具的运行加上
`--allow-env=AL_SFX_CACHE_DIR`，使该变量随受治理的子进程环境传递；分支结束后恢复变量，收尾时删除该临时目录。

## 守卫

`tests/cli/test_pack_entry_policy.al`。

## 验证记录（2026-12-31）

- macOS arm64：守卫通过；修复后运行完毕，工作目录下的 `alang-sfx` 目录数量不变。
