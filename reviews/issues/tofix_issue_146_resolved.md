# tofix_issue_146: str.strip/lstrip/rstrip 无参形态实现与 SPEC 同步（归档补建）

- **状态**: resolved（2026-10-12 审计方审计复核确认；本档案为 2026-11-07 审计方审计补建。原批次信息记录在跟踪表的状态列，未写成 tofix 文件）
- **登记日期**: 2026-10-08
- **关联**: `issue_146_strlib_whitespace_trim_20261008.md`

## 修复

实现 `17300502`：无参 `strip`/`lstrip`/`rstrip` 按空白集去首尾/左/右空白；
SPEC §12.3/§9.6.11 同步。

## 验收

- 守卫 `tests/string/test_strlib_trim.al` 通过；
- 审计方复核（2026-10-12）：实现与 SPEC 语义一致，守卫在案。
