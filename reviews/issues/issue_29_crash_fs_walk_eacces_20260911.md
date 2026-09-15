# Issue #29: fs.walk 遇不可读目录进程 abort（根级）或静默截断遍历（子级）

- **分类**：原生模块崩溃/契约失守（fs 模块）
- **风险等级**：高（根级 EACCES 进程 abort；子级 EACCES 无声丢数据）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §A2

## 现象

SPEC §12.3.6 `fs.walk` 承诺：

> 不可读的子树被**跳过**（与 Python `os.walk(onerror=None)` 一致）；根目录不可读/不存在/是文件则按异常表抛出（异常表列 `PermissionError`）

实测两条承诺均未兑现：

1. **根级 EACCES → 进程 abort**：
   ```
   terminate called after throwing an instance of 'std::filesystem::__cxx11::filesystem_error'
     what():  filesystem error: recursive directory iterator cannot open directory: Permission denied [/tmp/w3/z_locked]
   ```
   exit 134（SIGABRT），不是可捕获的 ALang 异常。
2. **子级 EACCES → 静默截断**：不可读子目录**之后**的可读兄弟子树永不产出，exit 0，无任何错误。

## 复现

```bash
mkdir -p /tmp/w3/z_locked /tmp/w3/z_ok && touch /tmp/w3/z_ok/g.txt && chmod 000 /tmp/w3/z_locked

# 子级截断：仅产出 /tmp/w3 与 /tmp/w3/z_locked，z_ok 丢失，EXIT=0
printf 'import fs\nfor e : fs.walk("/tmp/w3") { <: e[0] }\n' > /tmp/c2.al
./output/bin/al /tmp/c2.al

# 根级 abort：EXIT=134
printf 'import fs\nfs.walk("/tmp/w3/z_locked", function(p, d, f) { return true })\n' > /tmp/c2b.al
./output/bin/al /tmp/c2b.al
```

## 源码证据

- `modules/fs/fs_adapter.cc:2214` — 以**无 `error_code`** 形式构造 `std::filesystem::recursive_directory_iterator(resolvedPath)`；EACCES 时 `std::filesystem::filesystem_error` 逃逸到 C 边界 → `terminate()`。
- 子级路径：迭代器递增同样无 error_code 保护，失败即终止整个遍历（非"跳过继续"）。
- `modules/fs/` 目录自 2026-09-10 起无变更，以上行为在基线 `78cdcb41` 复现。
- SPEC 异常表（`fs.walk` 节）另列 `PermissionError | 权限不足 | EACCES`；实现 stat 阶段仅区分 ENOENT/ENOTDIR，其余（含 EACCES）→ `OSError`，异常表同样失实。

## 危害

- 对不可读目录（权限收紧、挂载点、其他用户目录）的常规运维扫描直接把进程打崩；
- 静默截断更隐蔽：备份/巡检类脚本会**无声漏掉部分子树**且退出码为 0。

## 修复方案建议（供开发者合入）

1. 迭代器构造与递增均改用 `std::error_code` 重载；根级 EACCES 映射 `PermissionError`（对齐异常表）。
2. 子树不可读按 `directory_options::skip_permission_denied` 语义跳过（对齐 SPEC"与 os.walk(onerror=None) 一致"）；或改 SPEC 为如实描述"截断"——二者取一，需所有者裁决。
3. 守卫测试：根级 EACCES 断言异常类与消息；子级 EACCES 断言后续可读子树仍被产出。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；异常表口径归 issue #43（fs 模块族）
