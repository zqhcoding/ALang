# issue_603: 打包入口守卫在受治理分支把自解压缓存写进仓库根目录

- **类别**: 测试守卫 / 打包（`tests/cli/test_pack_entry_policy.al` 的受治理分支）
- **风险**: 低（守卫每运行一次就在工作目录下留下 `alang-sfx/alpackentry-<哈希>` 目录，约 0.9 MB 的模块与字节码；套件每轮都运行
  该守卫，仓库根目录逐次累积未跟踪目录，污染工作区并容易混入提交）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方发现并修复，待审计方验收）

## 现象（macOS、Linux、Windows 三个构建主机）

运行 `tests/cli/test_pack_entry_policy.al` 之后，仓库根目录出现未跟踪目录 `alang-sfx/alpackentry-<哈希>/`，内含
`libfs`、`libos`、`libsys` 三个模块文件、`main.alc`、`packed_entry_app.alc`、`manifest.alb` 与 `.complete` 标记。
每次构建产物变化后哈希不同，目录逐次累积。

## 根因

守卫的受治理分支经 `--permission --allow-run` 启动父夹具，父夹具再启动打包产物。受治理运行只把 `env.read` 规则放行的
宿主变量交给子进程，`HOME` 不在其中；自解压运行时在平台缓存目录无法确定时把缓存根目录回落为当前目录下的
`alang-sfx`，解压目录因此落在仓库根目录。守卫结束时只清理了 `scratch`。

## 修复内容

守卫在受治理分支运行前把 `AL_SFX_CACHE_DIR` 指向单独创建的临时目录，并给父夹具的运行加上
`--allow-env=AL_SFX_CACHE_DIR`，使该变量随受治理的子进程环境传递；分支结束后恢复变量并在收尾时删除该临时目录。
运行时的缓存根目录回落规则不变。

## 复现测试用例

`tests/cli/test_pack_entry_policy.al`（仓库内既有守卫；修复后运行完毕，工作目录下不再新增 `alang-sfx` 目录）。

## 验收标准

守卫在三个平台上通过，运行后工作目录下没有新增 `alang-sfx` 目录。
