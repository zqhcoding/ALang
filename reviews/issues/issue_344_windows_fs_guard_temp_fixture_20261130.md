# Issue #344: [tests·高] 新增 fs 守卫的 Windows 分支引用不存在的 os.getenv 并以 %TEMP% 为删除根

- **分类**: 测试守卫（平台分支）
- **风险**: 高（名字修正后会在 Windows 实机上对用户临时目录整体 removeTree；当前则必然 NameError 中断）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30，四个守卫的 Windows 分支改为 `os.getEnv("TEMP") + "/alang_<守卫名>"` 专用子目录，begin/end 仍只 removeTree 该子目录；其余新守卫核查合规。POSIX 侧四守卫重跑全绿；Windows 实机验证在收尾批次补记）

## 现象

四个新增守卫的平台分支写法：

```al
if sys.platform == "windows" {
  BASE = os.getenv("TEMP")
}
if fs.exists(BASE) {
  fs.removeTree(BASE)
}
```

1. os 模块只导出 `getEnv`（`modules/os/os_module.cc` 注册表），`os.getenv` 不存在，Windows 上首行即抛错退出；
2. 一旦把名字改对，`fs.removeTree(%TEMP%)` 会在测试开始与结束两处清空用户整个临时目录。

涉及：`tests/fs/test_fs_copy_file_edges.al`、`test_fs_rename_edges.al`、`test_fs_write_family_edges.al`、`test_fs_open_mode_matrix.al`（首部与清理段）。

## 影响

Windows 实机跑套件必然失败；修复名字后则变成对用户环境的破坏性删除。属于"删除接口作用于错误目标"同族问题，只是发生在测试层。

## 根因方向

守卫模板照抄了 `/tmp` 常量形态又补了 Windows 分支，未核对 os 模块导出名，也未沿用仓内既有模式（如 `test_fs_remove_symlink.al` 在临时目录下建专用子目录）。

## 修复方向

Windows 分支改为 `os.getEnv("TEMP") + "/alang_<守卫名>"` 专用子目录，begin/end 都只 removeTree 该子目录；顺带核对其余新守卫的 BASE 均为 `/tmp/alang_*` 专用目录（已合规）。远端 Windows 实机验证后在本单记录。
