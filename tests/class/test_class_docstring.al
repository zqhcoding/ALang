import json
import fs
import os

'''This is a long docstring that adds many characters to the module.
It describes path searching priority, sample configs, etc.
Multiple lines of documentation text here.
'''

function Helper1() {
    home = os.getEnv("HOME")
    if home != void && home.len > 0 {
        return [home + "/.config/lamed/lamed.json"]
    }
    return []
}

function Helper2(path) {
    if !fs.exists(path) { return void }
    content = fs.readFile(path)
    if content == void || content.len == 0 { return void }
    return json.parse(content)
}

function Helper3(base, override) {
    if override == void { return base }
    result = base.copy()
    for k : override.keys() {
        result[k] = override[k]
    }
    return result
}

class BigClass {
    cache = {}
    loaded = false
    method Get() {
        if loaded { return cache }
        config = {}
        paths = Helper1()
        for path : paths {
            fc = Helper2(path)
            if fc != void {
                config = Helper3(config, fc)
                break
            }
        }
        if fs.exists(".lamed.json") {
            pc = Helper2(".lamed.json")
            if pc != void {
                config = Helper3(config, pc)
            }
        }
        envPath = os.getEnv("LAMED_CONFIG_PATH")
        if envPath != void && envPath.len > 0 {
            ec = Helper2(envPath)
            if ec != void {
                config = Helper3(config, ec)
            }
        }
        cache = config
        loaded = true
        return config
    }
    method GetP(name) {
        config = this.Get()
        if !cache.has("providers") { return void }
        p = cache["providers"]
        if p == void || !p.has(name) { return void }
        return p[name]
    }
    method GetAP() {
        config = this.Get()
        if !cache.has("defaultProvider") { return void }
        n = cache["defaultProvider"]
        if n == void { return void }
        return this.GetP(n)
    }
    method GetAM() {
        config = this.Get()
        if !cache.has("defaultModel") { return void }
        return cache["defaultModel"]
    }
    method BuildURL(provider) {
        if provider == void { return void }
        if !provider.has("baseURL") { return void }
        u = provider["baseURL"]
        if u == void || u.len == 0 { return void }
        if !u.endsWith("/") { u = u + "/" }
        if provider["type"] == "ollama" {
            if !u.endsWith("v1/") && !u.endsWith("v1") {
                return u + "v1/chat/completions"
            }
        }
        return u + "chat/completions"
    }
    method GetAll() {
        config = this.Get()
        if !cache.has("providers") { return [] }
        p = cache["providers"]
        if p == void { return [] }
        result = []
        for pn : p.keys() {
            prov = p[pn]
            if prov.has("models") {
                md = prov["models"]
                if md != void {
                    for mn : md.keys() {
                        result.append({"provider": pn, "model": mn})
                    }
                }
            }
        }
        return result
    }
    method SetAP(name) {
        config = this.Get()
        if !cache.has("providers") { return false }
        p = cache["providers"]
        if p == void || !p.has(name) { return false }
        cache["defaultProvider"] = name
        return true
    }
    method SetAM(name) {
        config = this.Get()
        provider = this.GetAP()
        if provider == void || !provider.has("models") { return false }
        m = provider["models"]
        if m == void || !m.has(name) { return false }
        cache["defaultModel"] = name
        return true
    }
}

_inst = BigClass()

function GetConfig() {
    extern _inst
    return _inst.Get()
}

function GetProvider(name) {
    extern _inst
    return _inst.GetP(name)
}

cfg = GetConfig()
<: "config len=" + str(cfg.len)
