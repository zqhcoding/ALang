# 571 — [测试基建/低] SPEC 子运行器 stderr 被静默丢弃 + delay fixture 就绪判定可被陈旧监听者满足

- **分类**: 测试（SPEC 运行器 fixture 生命周期 / 诊断性）
- **风险**: 低（不产生假绿；产生不可诊断的假红面，浪费定位时间）
- **日期**: 2026-12-25
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方加固完成，待审计方验收；加固记录见
  `reviews/issues/tofix_issue_571.md`）

## 现象（实测，macOS 本地，树 `a46b1f375`）

套件轮 `bash tests/run.sh --with-suites --only gc`（断点续跑轮）中
`tests/SPEC/16_stdlib_modules/4_http/test_http_timeout.al` 判负，客户端在首个请求即
`ConnectionRefusedError: http request: connection refused`（fixture 应在 127.0.0.1:19199）。
同一工作区随后 `bash tests/run.sh --spec --fresh` 全量 SPEC 重跑通过；同日更早的聚焦
`--spec` 轮 SPEC 473/473 全绿。失败轮无运行器 WARNING、无崩溃转储
（`<TMPDIR>/alang_crash/` 当日无新增），fixture 服务进程的 stderr 被运行器丢弃
（`> /dev/null 2>&1`），失败轮里服务侧发生了什么完全不可诊断。

## 缺陷面（实测复现，非推断）

1. **运行器 stderr 被静默丢弃（主缺陷，全平台）**：就绪循环的
   `exec 3>&- 3<&- 2>/dev/null || true` 里 `2>/dev/null` 是对 shell 持久的重定向——
   首次就绪成功后，SPEC 子运行器自己的 stderr（含其全部 WARNING 与 `bash -x` 诊断）
   落入 /dev/null 直到进程结束。实测：`bash -x` 下 trace 在该 exec 后消失；最小复现中
   exec 之后的 `echo >&2` 输出不可见而后续 stdout 正常。原 WARNING 分支因此在任何
   成功就绪过的运行里都不可见。
2. **就绪判定可被陈旧/外部监听者满足**：就绪探针只做裸 TCP connect（`/dev/tcp`），任何
   占用 19199 的监听者都能让探针通过；就绪循环不检查自身服务进程存活——本运行器的
   fixture 因 bind 冲突退出时，探针连到外部监听者即视为就绪，运行器对"自己的 fixture
   根本没起来"毫不知情（本地对照实验：占用 19199 后运行器照常进入用例轮且判定通过）。
3. **fixture 服务 stderr 被丢弃**（`> /dev/null 2>&1`）：启动失败（端口被占导致 bind
   失败退出）不留任何服务侧证据。

## 触发机制（推断，修复后复发可自证）

按上述代码面，SPEC 子运行器按套件轮次拉起 fixture：若上一轮服务未及完全退出（清理
竞窗）或端口被其他进程占用，本轮服务 bind 失败退出，就绪探针连到旧监听者通过，旧监听
者随即消失，首个客户端请求拒连——与实测单次红面形态一致；由于缺陷面 1，即使运行器
打印过 WARNING 也不可见。本地对照实验（独立端口）证实 fixture 对裸 TCP 连断探针健壮、
客户端路径正常，排除服务与客户端代码面。

## 期望

- 运行器自己的 stderr 全程有效（诊断不被自身重定向吞掉）；
- fixture 起不来时（无论原因），运行器给出命名的原因与服务侧 stderr，而不是让 http
  用例以 connection refused 的红面收场；
- 就绪判定不被外部监听者满足。

## 复现

```
# 失败路径：占住端口（自限寿，到期自停，无需人工终止），运行器应打印命名 ERROR：
output/bin/al tests/SPEC/support/delay_server.al 19199 900 &
bash tests/SPEC/run.sh          # 首行：ERROR: port 19199 is already in use ...
# 正常路径（端口空闲）：无 ERROR/WARNING，473/473 通过；bash -x 下 trace 在就绪
# 循环之后仍然可见（stderr 存活）。
```
