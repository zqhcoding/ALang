import json
import fs
import os

'''
Path searching priority:
1. env variable: ALAGENT_CONFIG
2. project: CWD/.alagent.json
3. global: $HOME/.config/alagent/config.json, 
   - Linux: $HOME/.config/alagent/config.json
   - macOS: $HOME/.config/alagent/config.json or $HOME/Library/Application Support/alagent/config.json
   - Windows: %APPDATA%/alagent/config.json

Sample config file:
{
  "defaultProvider": "volce",
  "defaultModel": "GLM-5.1",
  "temperature": 0.7,
  "topP": 0.9,
  "maxTokens": 8192,
  "stop": ["Observation:"],
  "maxSteps": 12,
  "systemPrompt": "You are a helpful assistant.",
  "providers": {
    "ollama": {
      "type": "ollama",
      "baseURL": "http://localhost:11434",
      "models": {
        "qwen3:8b": { "name": "qwen3:8b" }
      }
    },
    "volce": {
      "type": "openai",
      "baseURL": "http://113.46.219.251:8080/v1",
      "apiKey": "sk-xxx",
      "models": {
        "GLM-5.1": { "name": "GLM-5.1" }
      }
    }
  }
}
'''
_DEFAULT_JSON = "{\"defaultProvider\":\"ollama\",\"defaultModel\":\"qwen3:8b\",\"temperature\":0.0,\"topP\":1.0,\"maxTokens\":4096,\"stop\":[\"Observation:\"],\"maxSteps\":8,\"systemPrompt\":\"\",\"providers\":{\"ollama\":{\"type\":\"ollama\",\"baseURL\":\"http://localhost:11434\",\"models\":{\"qwen3:8b\":{\"name\":\"qwen3:8b\"}}}}}"

_cachedConfig = void
_defaultConfig = void

function _GetDefaults() {
    if _defaultConfig == void {
        _defaultConfig = json.parse(_DEFAULT_JSON)
    }
    return _defaultConfig.copy()
}

function _GetConfigDir() {
    home = os.getEnv("HOME")
    if home == void || home.len == 0 {
        home = os.getEnv("USERPROFILE")
    }
    if home == void || home.len == 0 {
        return void
    }
    return home + "/.config/alagent"
}

function _GetGlobalConfigPath() {
    dir = _GetConfigDir()
    if dir == void {
        return void
    }
    return dir + "/alagent.json"
}

function _LoadJsonFile(path) {
    if fs.exists(path) == false {
        return void
    }
    content = fs.readFile(path)
    if content == void || content.len == 0 {
        return void
    }
    return json.parse(content)
}

function _MergeConfig(base, override) {
    if override == void {
        return base
    }
    result = base.copy()
    keys = override.keys()
    for k : keys {
        result[k] = override[k]
    }
    return result
}

function GetConfig() {
    if _cachedConfig != void {
        return _cachedConfig
    }

    config = _GetDefaults()

    globalPath = _GetGlobalConfigPath()
    if globalPath != void {
        globalCfg = _LoadJsonFile(globalPath)
        if globalCfg != void {
            config = _MergeConfig(config, globalCfg)
        }
    }

    if fs.exists(".alagent.json") {
        projectCfg = _LoadJsonFile(".alagent.json")
        if projectCfg != void {
            config = _MergeConfig(config, projectCfg)
        }
    }

    envPath = os.getEnv("ALAGENT_CONFIG")
    if envPath != void && envPath.len > 0 {
        envCfg = _LoadJsonFile(envPath)
        if envCfg != void {
            config = _MergeConfig(config, envCfg)
        }
    }

    _cachedConfig = config
    return config
}

function GetProvider(name) {
    config = GetConfig()
    providers = config["providers"]
    if providers == void {
        return void
    }
    if providers.has(name) == false {
        return void
    }
    return providers[name]
}

function GetActiveProvider() {
    config = GetConfig()
    name = config["defaultProvider"]
    if name == void {
        return void
    }
    return GetProvider(name)
}

function GetActiveModel() {
    config = GetConfig()
    return config["defaultModel"]
}

function BuildUrl(provider) {
    if provider == void {
        return void
    }
    if provider.has("baseURL") == false {
        return void
    }
    baseURL = provider["baseURL"]
    if baseURL == void || baseURL.len == 0 {
        return void
    }
    if baseURL.endsWith("/") == false {
        baseURL = baseURL + "/"
    }
    if provider["type"] == "ollama" {
        if baseURL.endsWith("v1/") == false && baseURL.endsWith("v1") == false {
            return baseURL + "v1/chat/completions"
        }
    }
    return baseURL + "chat/completions"
}
