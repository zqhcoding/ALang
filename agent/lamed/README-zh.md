# Lamed — AI Agent

```
  ░█▓░░     Λ-gent
  █▒░█▒     <model> · <provider>
  █▒░█▒     <cwd>
```

Lamed 是一个基于 [Λ-Lang](https://gitee.com/zqhcoding/alang) 的 ReAct 风格终端 AI 代理，支持多 LLM 提供商、8 个内置工具、丰富的 TUI 和安全的沙箱执行。

## 特性

- **ReAct 循环** — Thought → Action → Observation → finish
- **多 LLM 提供商** — OpenAI 兼容 API、Ollama
- **8 个内置工具** — Bash、Read、Write、Edit、Glob、Grep、WebFetch、WebSearch
- **安全机制** — SSRF 防护、预批准命令/文件列表、破坏性操作用户确认
- **配置系统** — 优先级：环境变量 `LAMED_CONFIG_PATH` > 项目 `.lamed.json` > 全局配置（Linux: `~/.config/lamed/lamed.json`、macOS: `~/.config/lamed/lamed.json` 或 `~/Library/Application Support/lamed/lamed.json`、Windows: `%APPDATA%/lamed/lamed.json`）
- **丰富 TUI** — 16 种组件：Markdown 渲染、代码高亮、滚动框、表格、进度条等
- **REPL 命令** — `/clear`、`/history`

## 使用示例

![Lamed Demo](docs/lamed_demo_v0.1.png)

## 快速开始

```bash
./lamed
```

配置文件路径（按优先级从低到高，首个存在的生效）：

| 优先级 | 范围 | 路径 |
|--------|------|------|
| 1 | 环境 | `LAMED_CONFIG_PATH` 环境变量 |
| 2 | 项目 | 当前目录下的 `.lamed.json` |
| 3 | 全局 | Linux: `~/.config/lamed/lamed.json` |
| 3 | 全局 | macOS: `~/.config/lamed/lamed.json` 或 `~/Library/Application Support/lamed/lamed.json` |
| 3 | 全局 | Windows: `%APPDATA%/lamed/lamed.json` |

完整配置示例：

```json
{
  "defaultProvider": "ollama",
  "defaultModel": "qwen3:8b",
  "temperature": 0.0,
  "topP": 1.0,
  "maxTokens": 8192,
  "stop": ["Observation:"],
  "maxSteps": 15,
  "systemPrompt": "",
  "providers": {
    "ollama": {
      "type": "ollama",
      "baseURL": "http://localhost:11434",
      "models": {
        "qwen3:8b": { "name": "qwen3:8b" }
      }
    },
    "xxx": {
      "type": "openai",
      "baseURL": "http://xxx.xxx/v1",
      "apiKey": "sk-xxx-xxx",
      "models": {
        "xxx": { "name": "xxx" }
      }
    }
  }
}
```

## 项目结构

```
lamed/
├── lamed              # 启动脚本
├── repl.al            # 主 REPL 入口
├── agent/             # 核心代理逻辑
│   ├── core.al        # ReAct 循环
│   ├── llm.al         # LLM API 客户端
│   ├── prompt.al      # 系统提示词组装
│   ├── ui.al          # 终端界面
│   └── tui/           # TUI 组件库（16 种组件）
├── tools/             # 工具实现
├── tests/             # 测试用例
└── docs/              # 文档与截图
```

## 许可证

Apache 2.0
