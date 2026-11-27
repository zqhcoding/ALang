# Issue #340: [fs/配额·中] --max-fs-bytes 只覆盖三个写函数：句柄写入与 copy 族可绕过配额，且判定实现分裂在门控层

- **分类**: fs 模块（配额覆盖面 × 实现位置）
- **风险**: 中（`--max-fs-bytes` 的判定在 `GateNativeCallStr` 按函数名匹配，仅覆盖 `writeFile/writeBytes/appendFile` 的内容参数：`fs.open(path,"w")` 后的 `fh.write/writeBytes`、`copyFile`、`copyTree` 都不受配额约束——一个 100 字节配额的运行可以经句柄循环或单次大文件复制写出任意大小的数据；判定与授权分属两层也造成实现漂移空间（票 333 残留项））
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。配额实现单一化到 fs 模块：模块经新增的 `api->GetQuota(api,"fs")` 在每次副作用前判定，门控层的 `kContentFns` 特判删除。覆盖面扩展：`copyFile` 按源文件大小、`copyTree` 按整树字节数（创建目标前预检，见票 339）、句柄 `write`/`writeBytes` 按单次内容长度、增长的 `truncate` 按增量；`capability.setQuota` 的运行时收窄对下一次调用生效。口径保持"单次调用、等于上限放行、副作用前拒绝"。SPEC §20.7.1 与 §16.7 open 说明同步。回归：`tests/fs/test_fs_quota_families.al`；`tests/safety/test_safety_quotas.al` 与资源配额 SPEC 测试全绿）

## 现象

```bash
output/bin/al --max-fs-bytes=100 loop.al
# loop.al: f = fs.open("/tmp/big", "w"); 循环 f.write(每次 50 字节) —— 写出任意大小，无 BudgetExceededError
# 或：fs.copyFile("/path/2GB.iso", "/tmp/copy.iso") —— 无配额判定
```

## 影响

- 配额作为"尽力而为的量级控制"失效：句柄写入与复制是常规用法，绕过路径零门槛。
- 门控层按函数名匹配的特判（`kContentFns`）天然覆盖不到对象方法，后续新增写接口也会漏。

## 根因方向

配额检查挂在调用边界的按函数名分类上，而对象方法不带 `NativeFuncExt` 元数据（票 333 记录的残留项）。正确的位置是唯一知道"这次要写多少字节"的层——fs 模块自身，在副作用前向 VM 查询当前上限。

## 修复方向（已落地）

- fs 模块新增 `FsCheckWriteBudget`（经 `GetQuota("fs")`，0 = 不限制），在 `writeFile`/`writeBytes`/`appendFile`/`copyFile`/`copyTree`/`file.write`/`file.writeBytes`/增长的 `file.truncate` 的副作用前调用；拒绝抛 `BudgetExceededError`（kind `"fs"`，与原门控异常同形）。
- `copyTree` 预检在创建目标目录之前完成，配额拒绝不产生任何目标侧副作用；`copyFile` 在 stat 源之后、打开目标之前。
- 门控层配额特判删除，`--max-fs-bytes` 语义文档更新（覆盖清单见 SPEC §20.7.1 表）。

## 复现

```bash
# 修复前：handleWrite/copyFile/copyTree 三段失败（写出成功、无异常）
# 修复后：八种写形状的"超限拒绝 + 等于放行 + 目标零副作用 + 运行时收窄"全过
output/bin/al tests/fs/test_fs_quota_families.al
```
