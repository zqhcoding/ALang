# 578 — [CLI pack/中] `--pack-lib` 只按文件名放置额外文件，同名的文件被静默丢弃；缺少按目录打入的选项

- **分类**: CLI pack（打包器 payload 条目命名）
- **风险**: 中（下游把多套许可证文件打进发布包时，不同目录下同名的 `LICENSE`、`NOTICE`、`THIRD-PARTY.md` 只能各留一份，其余文件没有任何提示地丢失；下游只能改用一个合并后的文件绕开）
- **日期**: 2026-12-28
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收）

## 现象（实测，macOS 构建主机，树 7d8e17993）

准备两个目录，各放一个名为 `LICENSE` 的文件，内容分别是 `alang license` 和 `aui license`。用 `--pack-lib`
把两个文件都打进包，再运行产物，让它报告解压目录（`AL_APP_DIR`）里的 `LICENSE` 内容和条目列表：

```
$ output/bin/al -o <scratch>/app --app-tag repro578 --pack \
    --pack-lib <scratch>/alang/LICENSE --pack-lib <scratch>/aui/LICENSE <scratch>/app.al
Packed <scratch>/app (396369 bytes payload, 6 files) app tag 'repro578'
$ <scratch>/app
REPORT: LICENSE=alang license entries=.complete,LICENSE,app.alc,libfs.dylib,libos.dylib,main.alc,manifest.alb
```

打包退出码为 0，没有任何警告。解压目录里只有一个 `LICENSE`，内容是第一个文件的；第二个文件不在包里。
payload 报告 6 个文件，两个 `--pack-lib` 只计入一个。

同一棵树上，按目录打入的选项不存在。守卫在修复前的输出：

```
$ output/bin/al tests/cli/test_pack_dir_layout.al
[AL3001] tests/cli/test_pack_dir_layout.al:32:12: AssertionError: packing with --pack-dir produced no artifact: Usage: al [OPTIONS] ...
```

退出码 1。

## 关键鉴别事实

- 包的格式和解压程序已经支持带目录的条目名。`lang/cli/self_extract.h` 的 `IsSafeEntryName` 按 `/`
  分段校验条目名（拒绝空段、`.`、`..`、反斜杠、冒号），解压循环在写每个条目之前为它的父目录执行
  `create_directories`。限制只在打包器给条目取名的那一处。
- `--pack-dir <目录>` 这种“保留子目录结构”的写入路径在同文件里已有现成实现：`CollectDirSources`
  递归遍历目录，按相对于目录的路径生成条目名，目前只用于 `--bundle` 的输出目录。
- 规范（SPEC §18.2 完整选项表与打包示例）只定义了 `--pack-lib <FILE>`：额外文件“按文件名”复制到
  payload 根目录。两个同名文件去争同一个条目名，是规范定义下的必然结果；下游需要的“按目录打入并
  保留结构”在规范里没有对应选项。

## 根因

`lang/cli/pack.cc` 处理 `--pack-lib` 时取 `fs::path(lib).filename()` 作为条目名，路径信息在这一步
丢失。随后 `FlatArchive::Add` 发现条目名（不区分大小写）已存在就直接返回，不报告，所以第二个文件
无声消失。

## 期望

新增选项 `--pack-dir <DIR>`：把目录下的全部常规文件打进 payload，条目名是相对于该目录的路径，
子目录结构和同名文件都保留。`--pack-lib` 的行为不变。目录无法遍历，或某个条目名不符合 payload
安全要求时，打包失败并指明是哪个目录或哪个条目。

## 复现命令

```
cd <checkout>
output/bin/al tests/cli/test_pack_dir_layout.al
```

守卫：`tests/cli/test_pack_dir_layout.al`。它准备一个含 `alang/LICENSE`、`aui/LICENSE` 和
`alang/LICENSES/notice.txt` 的目录，以 `--pack-dir` 打包一个报告解压目录内容的小程序，断言三个
文件都在且内容正确；再准备一个含不安全条目名（`a\b.txt`，仅 POSIX 分支）的目录，断言打包失败且
错误信息指明该条目。

## 验收标准

1. 守卫 `tests/cli/test_pack_dir_layout.al` 通过。
2. `output/bin/al --help` 与规范选项表列出 `--pack-dir <DIR>`。
3. 以 `--pack-dir` 打开的两个同名文件在解压目录里各自出现在自己的子目录下。
4. `--pack-lib` 的现有行为（按文件名放到根目录）不变。
