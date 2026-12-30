# 580 — [库/fs/中] fs.exists 看不见 Windows 的 AF_UNIX 端点文件（reparse point 查询不解析）

- **分类**: fs 模块 / 平台（Windows）
- **风险**: 中（以文件存在性为条件的 Unix socket 就绪轮询在 Windows 上永远为假；
  连接本身不受影响，非崩溃、非静默错值）
- **日期**: 2026-12-28
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收；根因经代码链路核实并更正原推断，见根因节）

## 现象（实测，Windows 构建机，2026-12-28 构建）

`al verify --control=unix:<path>` 的 Unix 控制通道在 Windows 上正常建立端点
（`socket.unixConnect` 连接成功、hello/advanceTime 往返完成），但同一个路径的
`fs.exists(path)` 返回 false：端点文件已存在且可连接，存在性查询看不见它。
对照 POSIX（macOS/Linux），Unix domain socket 是普通 inode，`fs.exists` 返回 true。

实测探针输出（build/r13/probe_fsexists.al，宿主直接运行）：

```
CONNECTED=true
EXISTS=false
```

连接与存在性检查针对同一路径（%TEMP% 下的 `al_*/ctl.sock`）先后执行，
连接成功在先、存在性检查在后，排除了时序因素。

## 影响

以 `fs.exists` 轮询 Unix socket 就绪状态的代码在 Windows 上无限等待。
本仓库内 `tests/safety/test_safety_sandbox_unix.al` 的就绪等待即命中：
文件存在性门在 Windows 上永不满足，守卫 60 秒预算判负；守卫已改用
连接式就绪探测（见 2026-12-28 的 sandbox unix guard 提交），文件存在性
路径保留给需要它的一方。

## 根因（2026-12-28 更正：原推断写错，以下为代码链路核实）

原推断（“fs.exists 底层走 GetFileAttributes 形态的属性查询，对 reparse point 不可见”）
不成立：`fs.exists` 实际走 `ResolvePath`（`weakly_canonical`）+ `PlatformStat`，Windows
分支用的是 CRT 的 `_wstat`。真实链路：

1. CRT `_wstat` 需要先打开路径；AF_UNIX 端点是带 AF_UNIX 专属 tag 的
   `IO_REPARSE_POINT` 文件，不带 `FILE_FLAG_OPEN_REPARSE_POINT` 的打开会被拒绝，
   `_wstat` 因此失败（ENOENT 形态）——存在性查询返回 false。
2. 属性查询（`GetFileAttributesW`，`isWritable`/`isLink` 所用的形态）不需要打开文件，
   能正常看到该目录项——方向与原推断相反。
3. `isFile`/`isDir` 同走 `_wstat`，对端点返回 false，与 POSIX（`S_ISREG`/`S_ISDIR`
   均不成立）恰好一致，无需改动。

修复方向（已实现）：`fs.exists` 在 `_wstat` 失败时回退属性查询，两平台对齐“端点计入
存在性”；其余 stat 类调用面（21 处）行为不变。

## 复现

```
al verify --control=unix:<scratch>/ctl.sock <sleeper.al>   # sleeper 为虚拟睡眠脚本
# 另一进程：
socket.unixConnect("<scratch>/ctl.sock", 5)                # 成功
fs.exists("<scratch>/ctl.sock")                            # Windows: false；POSIX: true
```

## 修复与守卫（2026-12-28）

- `modules/fs/fs_adapter.cc` 的 `FsExists`：Windows 分支在 `_wstat` 失败时回退
  `GetFileAttributesW`（属性查询不打开文件，对重解析点可见），其余平台不变。
- `tests/fs/test_fs_exists_unix_endpoint.al`（三平台）：以 `al verify
  --control=unix:` 承载端点，连接就绪后断言 `fs.exists` 为真、`isFile`/`isDir`
  为假，advanceTime 结束运行后清理。
- `SPEC_zh.md`/`SPEC_en.md` fs 边界节：写明 Unix 域套接字端点文件计入存在性，
  `isFile`/`isDir` 对其为假。
