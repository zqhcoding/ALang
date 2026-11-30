# Issue #347: [vm·中] os.chDir/os.chmod 门控展开 ~ 而实现用字面路径：判定与执行不一致

- **分类**: 治理（fs.write 门控 vs os 模块实现）
- **风险**: 中（home 授权可被用于对 cwd 下字面 `~` 目录的 chmod；home deny 规则拒绝一个根本不触碰 home 的操作）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。按票推荐方向修实现侧：os 模块新增 `OsExpandTilde`（HOME/USERPROFILE + ~user passwd 展开与门控/fs 同模型），`OsChdir`/`OsChmod` 把展开后路径交给 syscall。A/B 复现：旧二进制 home 授权下 `chDir("~/sub")` 落到 cwd 字面 `~` 目录报 FileNotFoundError，新二进制落点为真实 home 子目录；deny 臂拒绝不变。守卫：`test_capability_fs_tilde.al` 补 os.chDir/chmod 四臂（授权生效/拒绝不动，chmod 以 permission 位断言），os 侧两守卫同跑绿）

## 现象

门控对 `os.chDir`/`os.chmod` 以 `CheckFsPath(path, true)` 判 fs.write；`CheckFsPath → CanonicalizePath` 会展开 `~` 前缀。但 `OsChdir`/`OsChmod` 把原始字符串直接交给 `chdir()`/`chmod()`，从不展开 `~`。于是 `os.chDir("~/x")`：门控判 `$HOME/x`，内核收 `<cwd>/~/x`。授权放大与拒绝错位两个方向都成立。

## 影响

判定路径模型与执行层不一致，属于与票 334 同族的"门控/实现两侧路径模型必须一致"问题，只是方向相反（这次是门控单侧展开）。

## 根因方向

票 334 修复在门控层统一做了展开；fs 模块两侧都展开所以一致，os 模块 chDir/chmod 两侧不一致。

## 修复方向

两个方向二选一并配守卫：`OsChdir`/`OsChmod` 增加与 fs 相同的 `~` 展开（推荐，同时修复"用户直觉"），或门控对 os 模块跳过展开。守卫：`--allow-fs=$HOME` 下 `os.chDir("~/...")` 放行且真实生效；`--deny-fs=$HOME` 下拒绝且字面 `~` 目录不受影响。
