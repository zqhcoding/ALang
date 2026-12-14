#267 — [lsp/Windows] als 语言服务端在 Windows 从未构建且 stdio 管道无响应（WaitReadable/ReadMessage 路径未验证）

- **类别**: LSP 服务端 / Windows 平台启用缺口
- **风险**: 中（lsp 测试类目在 Windows 全部失败：als.exe 缺失、服务端无响应；
  不影响 al 解释器本体）
- **日期**: 2026-11-05
- **状态**: open（两段式：构建缺口已修复，stdio 无响应待查）

## 观测行为（实测，Windows 构建主机）

1. **构建缺口（已修复）**：CMake 定义了 `als` 目标，但 build.ps1 的 MSVC 路径
   按硬编码目标清单（al/lang/模块）逐个构建，从未包含 `als`；产物收集也只拷贝
   al.exe。Windows 检出目录没有 `output/bin/als.exe`，tests/lsp 全部 10 例在
   全部 3 轮以 `als binary not found` 失败。已由单独提交修复（目标清单与产物拷贝）。

2. **stdio 无响应（本单主体，待查）**：als.exe 构建出来后仍无法工作：

   - os.spawn 管道对：lsp_client 发送 initialize（写成功），10s 内零响应
     （探针 readMessage 轮询 200ms × 50 次，NO-RESPONSE）；
   - `< 文件` 重定向驱动：服务端无限挂起不退出（即使随后发送 exit 通知）。

   根因方向：server.cc `WaitReadable()` 的 Windows 分支用
   `PeekNamedPipe(_get_osfhandle(0))` 轮询。对文件句柄该 API 必然失败
   （非命名管道对象），`Run()` 循环每 200ms 超时后 `FlushDueDiagnostics()`
   再轮询，永不读取、永不退出，与重定向挂起现象吻合；管道对场景同样无响应，
   需排查 `_get_osfhandle(0)` 在 os.spawn 继承句柄上的取值与类型、
   `jsonrpc::RawRead`（`::_read`）在 Windows 管道上的阻塞语义
   （`_read` 对管道一次返回可用字节，但头部解析若依赖多次短读需验证），
   以及 al 侧 `os.spawn` 的 stdin 管道继承是否正确。

   LSP 批次此前从未在 Windows 构建或运行过服务端，该平台的 stdio 路径属于首次验证。

## 复现命令（Windows 构建主机）

```
powershell -File build.ps1            # 修复后产出 output\bin\als.exe
powershell -File tests\run.ps1 -Only lsp
# 修复前：全部 fail（als binary not found）
# 修复后：initialize 10s 无响应（本单主体）
# 最小探针：spawn als.exe，写 initialize 帧，readMessage(200) 轮询 10s
```

## 影响范围

- tests/lsp 类目在 Windows 不可用（其余类目不受影响）。
- 上游 LSP 批次的 Windows 验证缺失：build.ps1 目标清单漏项已补，
  stdio 响应路径需要一次专门的 Windows 调试轮。

## 复核（2026-12-07）

审计方复核：本机（macOS arm64）无法驱动 Windows 宿主症状面，状态无变化；随 Windows 实机验证批次一并处理。
