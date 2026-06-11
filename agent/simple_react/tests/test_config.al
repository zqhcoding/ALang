import ../agent/_config
import json

passed = 0
failed = 0

function check(name, cond) {
    if cond {
        passed = passed + 1
    } else {
        <: "FAIL: " + name + "\n"
        failed = failed + 1
    }
}

# ==========================================
# 1. Default config values
# ==========================================
cfg = _config.GetConfig()
check("defaultProvider is ollama", cfg["defaultProvider"] == "ollama")
check("defaultModel is qwen3:8b", cfg["defaultModel"] == "qwen3:8b")
check("temperature default 0.0", cfg["temperature"] == 0.0)
check("topP default 1.0", cfg["topP"] == 1.0)
check("maxTokens default 4096", cfg["maxTokens"] == 4096)
check("maxSteps default 8", cfg["maxSteps"] == 8)
check("systemPrompt default empty", cfg["systemPrompt"] == "")
stop = cfg["stop"]
check("stop is list", stop != void)
check("stop has Observation", stop.len > 0 && stop[0] == "Observation:")

providers = cfg["providers"]
check("providers exists", providers != void)
check("ollama provider exists", providers["ollama"] != void)

# ==========================================
# 2. Provider lookup
# ==========================================
p = _config.GetActiveProvider()
check("active provider is ollama type", p["type"] == "ollama")
check("active provider baseURL", p["baseURL"] == "http://localhost:11434")
models = p["models"]
check("ollama has models", models != void)
check("ollama has qwen3:8b", models["qwen3:8b"] != void)

m = _config.GetActiveModel()
check("active model is qwen3:8b", m == "qwen3:8b")

p2 = _config.GetProvider("ollama")

p3 = _config.GetProvider("nonexistent")
check("GetProvider missing returns void", p3 == void)

p2Type = p2["type"]
p2Url = p2["baseURL"]
check("GetProvider ollama type", p2Type == "ollama")
check("GetProvider ollama url", p2Url == "http://localhost:11434")

# ==========================================
# 3. URL building
# ==========================================
check("Ollama URL v1/chat/completions", _config.BuildUrl(p) == "http://localhost:11434/v1/chat/completions")

openaiProv = json.parse("{\"type\":\"openai\",\"baseURL\":\"http://xxx:8080/v1\"}")
check("OpenAI URL with /v1", _config.BuildUrl(openaiProv) == "http://xxx:8080/v1/chat/completions")

openaiProv2 = json.parse("{\"type\":\"openai\",\"baseURL\":\"http://xxx:8080\"}")
check("OpenAI URL without /v1", _config.BuildUrl(openaiProv2) == "http://xxx:8080/chat/completions")

openaiProv3 = json.parse("{\"type\":\"openai\",\"baseURL\":\"http://xxx:8080/v1/\"}")
check("OpenAI URL trailing /v1/", _config.BuildUrl(openaiProv3) == "http://xxx:8080/v1/chat/completions")

ollamaProv2 = json.parse("{\"type\":\"ollama\",\"baseURL\":\"http://localhost:11434/\"}")
check("Ollama URL trailing /", _config.BuildUrl(ollamaProv2) == "http://localhost:11434/v1/chat/completions")

check("BuildUrl void", _config.BuildUrl(void) == void)

noUrlProv = json.parse("{\"type\":\"ollama\"}")
check("BuildUrl no baseURL", _config.BuildUrl(noUrlProv) == void)

# ==========================================
# 4. Config merging (write .alagent.json test)
# ==========================================
_mergeBase = json.parse("{\"a\":1,\"b\":2}")
_mergeOv = json.parse("{\"b\":3,\"c\":4}")
_merged = _config._MergeConfig(_mergeBase, _mergeOv)
check("merge overwrites", _merged["a"] == 1 && _merged["b"] == 3)
check("merge adds new", _merged["c"] == 4)

# ==========================================
# 5. Config dir detection
# ==========================================
_homeDir = _config._GetConfigDir()
check("config dir found", _homeDir != void)
check("config dir ends with alagent", _homeDir.endsWith("alagent"))

_globalPath = _config._GetGlobalConfigPath()
check("global path ends with alagent.json", _globalPath.endsWith("alagent.json"))

# ==========================================
<: "=== " + str(passed) + "/" + str(passed + failed) + " passed ===\n"
