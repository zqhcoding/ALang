# 580 — [库/fs/中] fs.exists 看不见 Windows 的 AF_UNIX 端点文件（reparse point 查询不解析）

- **分类**: fs 模块 / 平台（Windows）
- **风险**: 中（以文件存在性为条件的 Unix socket 就绪轮询在 Windows 上永远为假；
  连接本身不受影响，非崩溃、非静默错值）
- **日期**: 2026-12-28
- **状态**: open（2026-12-28 取证立案，根因方向已定）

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

## 根因方向

Windows 的 AF_UNIX 端点是带 `IO_REPARSE_POINT`（AF_UNIX 专属 tag）的文件，
`fs.exists` 的底层属性查询（GetFileAttributes 形态的调用）对该 reparse point
返回失败或不可见，而目录枚举与 socket 连接路径不受影响。修复方向为 fs 模块
的存在性查询对该形态改用能解析 reparse point 的查询（或在文档层面明确
socket 端点文件不参与存在性语义，两平台对齐其一），由 fs 模块属主定夺。

## 复现

```
al verify --control=unix:<scratch>/ctl.sock <sleeper.al>   # sleeper 为虚拟睡眠脚本
# 另一进程：
socket.unixConnect("<scratch>/ctl.sock", 5)                # 成功
fs.exists("<scratch>/ctl.sock")                            # Windows: false；POSIX: true
```
