import ../agent/_config
import json
import os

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
# 1. No config file → void defaults
# ==========================================
cfg = _config.GetConfig()
check("config is dict", cfg != void)

p = _config.GetActiveProvider()
check("no config → no active provider", p == void)

m = _config.GetActiveModel()
check("no config → no active model", m == void)

p3 = _config.GetProvider("nonexistent")
check("GetProvider missing returns void", p3 == void)

# ==========================================
# 2. URL building (providers built programmatically)
# ==========================================
ollamaProv = json.parse("{\"type\":\"ollama\",\"baseURL\":\"http://localhost:11434\"}")
check("Ollama URL v1/chat/completions", _config.BuildUrl(ollamaProv) == "http://localhost:11434/v1/chat/completions")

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
# 3. Config merging
# ==========================================
_mergeBase = json.parse("{\"a\":1,\"b\":2}")
_mergeOv = json.parse("{\"b\":3,\"c\":4}")
_merged = _config._MergeConfig(_mergeBase, _mergeOv)
check("merge overwrites", _merged["a"] == 1 && _merged["b"] == 3)
check("merge adds new", _merged["c"] == 4)

# ==========================================
# 4. Global config paths
# ==========================================
_paths = _config._GetGlobalConfigPaths()
check("at least one global path", _paths.len > 0)

# Check path content for known platforms
_ap = os.getEnv("APPDATA")
_home = os.getEnv("HOME")
if _ap != void && _ap.len > 0 {
    check("APPDATA path present", _paths[0] == _ap + "/alagent/alagent.json")
}
if _home != void && _home.len > 0 {
    check("HOME .config path present", _paths.contains(_home + "/.config/alagent/alagent.json"))
    check("HOME Library path present", _paths.contains(_home + "/Library/Application Support/alagent/alagent.json"))
}

# ==========================================
<: "=== " + str(passed) + "/" + str(passed + failed) + " passed ===\n"
