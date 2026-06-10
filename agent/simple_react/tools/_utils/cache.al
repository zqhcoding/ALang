import time

function RemoveFromList(list, key) {
    i = 0
    while i < list.len {
        if list[i] == key {
            list.pop(i)
            return
        }
        i = i + 1
    }
}

function NewCache(maxSize, ttlMs) {
    return {
        "data": {},
        "maxSize": maxSize,
        "ttlMs": ttlMs,
        "accessList": []
    }
}

function CacheGet(cache, key) {
    data = cache["data"]
    if not data.contains(key) {
        return void
    }
    entry = data[key]
    nowMs = time.timeNs() / 1000000
    if nowMs >= entry["expiresAt"] {
        data.remove(key)
        RemoveFromList(cache["accessList"], key)
        return void
    }
    RemoveFromList(cache["accessList"], key)
    cache["accessList"].append(key)
    return entry["value"]
}

function CacheSet(cache, key, value) {
    data = cache["data"]
    nowMs = time.timeNs() / 1000000
    expiresAt = nowMs + cache["ttlMs"]
    if data.contains(key) {
        data[key] = {"value": value, "expiresAt": expiresAt}
        RemoveFromList(cache["accessList"], key)
        cache["accessList"].append(key)
        return cache
    }
    while cache["accessList"].len >= cache["maxSize"] {
        lruKey = cache["accessList"].first()
        data.remove(lruKey)
        cache["accessList"].remove(lruKey)
    }
    data[key] = {"value": value, "expiresAt": expiresAt}
    cache["accessList"].append(key)
    return cache
}

function CacheClear(cache) {
    cache["data"] = {}
    cache["accessList"] = []
    return cache
}

function CacheSize(cache) {
    return cache["accessList"].len
}
