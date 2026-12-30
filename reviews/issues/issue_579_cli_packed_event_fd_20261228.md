# 579 — [CLI/中] 打包程序未初始化事件描述符，结构化事件写到 0 号描述符

- **分类**: CLI（打包程序参数解析）
- **风险**: 中（每个打包产物在 macOS/Linux 的终端里运行都会把 JSON 事件行打到终端上，和应用的界面输出混在一起；不涉及数据错误或崩溃，但随包发布的产物全部可见）
- **日期**: 2026-12-28
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收）

## 现象（实测，macOS 构建主机，树 2cde6d0e6）

下游用打包器生成的图形应用产物在终端里启动时，启动瞬间和每次调用子进程（如读取 git 状态）都会
向终端输出一行结构化事件 JSON，断续刷在界面上。产物自身没有任何事件相关配置。典型输出：

```
{"schemaVersion":1,"type":"policy_effective","phase":"startup","wallNs":...,"pid":69577,"sessionId":"...","errorCode":"POLICY_EFFECTIVE",...}
{"schemaVersion":1,"type":"process_spawn","phase":"process",...,"errorCode":"PROCESS_SPAWN","details":{"exe":"/bin/sh","argv":["/bin/sh","-c","git -C '...' status --porcelain=v1 -b"],"source":"popen"}}
{"schemaVersion":1,"type":"process_exit","phase":"process",...,"errorCode":"PROCESS_EXIT","details":{"exitCode":0,"source":"popen"}}
```

四行事件的 `pid` 相同，均为产物进程自身；`policy_effective` 的 `lockState` 为 `{"locked":false,"source":"cli"}`。
干净的隔离环境（无任何 `AL_` 环境变量）同样复现，排除环境注入。

仓库内守卫在修复前的输出（退出码 1）：

```
$ output/bin/al tests/cli/test_pack_app_event_sink.al
[AL3001] tests/cli/test_pack_app_event_sink.al:45:16: AssertionError: structured events reached descriptor 0: {"schemaVersion":1,"type":"policy_effective",...
{"schemaVersion":1,"type":"process_spawn",...
{"schemaVersion":1,"type":"process_exit",...
```

守卫把打包产物以 `0<>文件` 方式运行（0 号描述符接到一个可写文件），事件全部落进该文件。

## 关键鉴别事实

- `lang/cli/options.cc` 的 `GetOptionsSfx`（打包程序参数解析）用 `struct arguments arguments = {};`
  整体清零，之后没有给 `eventFd` 赋值；`options.h` 中 `int eventFd;` 的"未设置"哨兵值是 -1。
- `lang/cli/main.cc` 的运行时装配以 `if (args.eventFd >= 0) vm.SetEventFd(args.eventFd);` 判定
  事件通道，清零后的 0 恰好是合法描述符，于是 VM 把 0 号描述符当作事件接收端。
- 源码运行的两个解析路径都显式初始化 `arguments.eventFd = -1;`（`GetOptionsWin` 与 POSIX 的
  `GetOptions`），所以源码方式运行不受影响；`AL_OPTIONS` 与 `AL_INHERITED_OPTIONS` 两个环境
  通道均不接受 `--event-fd`（非控制选项），产物也不读 `AL_OPTIONS`，环境注入可排除。
- 规范（SPEC §18.5 打包程序参数面）定义打包产物绕过解释器选项解析；`--event-fd` 是解释器选项，
  未显式给出时事件通道不应打开。事件写到 0 号描述符与该契约矛盾。
- Windows 上 0 号描述符（控制台输入句柄/管道读端）不可写，写入静默失败，因此缺陷在 Windows
  产物上不可见；macOS 实测可见，Linux 走同一段代码。

## 根因

`GetOptionsSfx` 依赖整体清零初始化，漏掉了 `eventFd` 这个以 -1 为哨兵的字段；0 被下游
`>= 0` 判定当成已配置的事件描述符。

## 期望

打包产物在未显式给出事件选项时不打开事件通道：`GetOptionsSfx` 把 `eventFd` 初始化为 -1，
与源码运行的解析路径一致。显式 `--event-fd <FD>` 的行为不变。

## 复现命令

```
cd <checkout>
output/bin/al tests/cli/test_pack_app_event_sink.al
```

守卫：`tests/cli/test_pack_app_event_sink.al`。它打包一个调用一次 `os.popen` 并打印标记的小程序，
以 `0<>文件` 方式运行产物（Windows 分支为 `<文件`），断言标记到达 stdout、stdout 与 0 号描述符
文件里都没有 `schemaVersion` 事件行。

## 验收标准

1. 守卫 `tests/cli/test_pack_app_event_sink.al` 通过。
2. 源码运行（`al <script>`）不带 `--event-fd` 时事件通道不打开（既有用例不回归）。
3. 显式 `--event-fd <FD>` 的事件写入行为不变（`tests/cli/` 既有的 events 用例保持通过）。
