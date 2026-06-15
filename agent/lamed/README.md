# Lamed — AI Agent

```
  ░█▓░░     Λ-gent
  █▒░█▒     <model> · <provider>
  █▒░█▒     <cwd>
```

Lamed is a **ReAct-style** terminal AI agent built in [Λ-Lang](https://gitee.com/zqhcoding/alang), with multi-provider LLM support, 8 built-in tools, a rich TUI, and secure sandboxed execution.

## Features

- **ReAct Loop** — Thought → Action → Observation → finish
- **Multi-LLM Providers** — OpenAI-compatible API, Ollama
- **8 Built-in Tools** — Bash, Read, Write, Edit, Glob, Grep, WebFetch, WebSearch
- **Safety** — SSRF protection, pre-approved commands/files, user confirmation for destructive actions
- **Config System** — Priority: env (`LAMED_CONFIG_PATH`) > project (`.lamed.json`) > global (Linux: `~/.config/lamed/lamed.json`, macOS: `~/.config/lamed/lamed.json` or `~/Library/Application Support/lamed/lamed.json`, Windows: `%APPDATA%/lamed/lamed.json`)
- **Rich TUI** — 16 widgets: Markdown rendering, code highlighting, scrollable boxes, tables, progress bars, etc.
- **REPL Commands** — `/clear`, `/history`

## Demo

![Lamed Demo](docs/lamed_demo_v0.1.png)

## Quick Start

```bash
./lamed
```

Config is auto-generated on first run. Config paths (first existing wins, higher priority overwrites lower):

| Priority | Scope | Path |
|----------|-------|------|
| 1 | Environment | `LAMED_CONFIG_PATH` env var |
| 2 | Project | `.lamed.json` in current directory |
| 3 | Global | Linux: `~/.config/lamed/lamed.json` |
| 3 | Global | macOS: `~/.config/lamed/lamed.json` or `~/Library/Application Support/lamed/lamed.json` |
| 3 | Global | Windows: `%APPDATA%/lamed/lamed.json` |

Full config example:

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

## Project Structure

```
lamed/
├── lamed              # Entry script
├── repl.al            # Main REPL
├── agent/             # Core agent logic
│   ├── core.al        # ReAct loop
│   ├── llm.al         # LLM API client
│   ├── prompt.al      # System prompt assembly
│   ├── ui.al          # Terminal UI
│   └── tui/           # TUI widget library (16 widgets)
├── tools/             # Tool implementations
├── tests/             # Test suites
└── docs/              # Docs & screenshots
```

## License

Apache 2.0
