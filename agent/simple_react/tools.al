# Tool functions for the ReAct agent.

import os
import json
import fs
import net

# Strip Wikipedia HTML formatting tags from search result snippets.
# Removes <span class="searchmatch">, </span>, and <span > tags only.
function StripHtmlTags(s) {
    result = s.replace("<span class=\"searchmatch\">", "")
    result = result.replace("</span>", "")
    result = result.replace("<span >", "")
    return result
}

# Interactive confirmation prompt for destructive operations.
# Prints the tool name and description, then waits for user y/N input on stdin.
# Returns true only when the user explicitly types "y" or "Y".
# On Ctrl-D / EOF, returns false (safe default, cancels the action).
function _ConfirmAction(toolName, description) {
    <: "\n"
    <: "=== " + toolName + " ===\n"
    <: description + "\n"
    <: "Execute? [y/N] > "
    answer = readLine()
    if answer == void {
        <: "\n"
        return false
    }
    lc = answer.trim().lower()
    return lc == "y"
}

# Execute a shell command. JSON args: {command: str, description?: str}.
# Merges stderr into stdout via "2>&1". Truncates output beyond 30000 chars.
# Requires interactive y/N confirmation via stdin before execution.
# The description field (optional) tells the user what the command does.
function Bash(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Bash[{\"command\": \"...\", \"description\": \"...\"}])"
    }
    cmd = data.get("command")
    if cmd == void || cmd.len == 0 {
        return "Error: 'command' is required"
    }
    desc = data.get("description")
    if desc == void {
        desc = cmd
    }
    if not _ConfirmAction("Bash", desc) {
        return "(cancelled by user)"
    }
    try {
        result = os.popen(cmd + " 2>&1", "r")
        maxLen = 30000
        if result.len > maxLen {
            result = result.slice(0, maxLen) + "\n... (truncated at " + maxLen + " chars)"
        }
        return result
    } catch e {
        return "Error: " + e
    }
}

# Read a file's contents as a string. JSON args: {path: str}.
# Returns the full file content. Errors if the file does not exist or is unreadable.
function Read(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Read[{\"path\": \"...\"}])"
    }
    path = data.get("path")
    if path == void || path.len == 0 {
        return "Error: 'path' is required"
    }
    try {
        if not fs.exists(path) {
            return "Error: file not found: " + path
        }
        return fs.readFile(path)
    } catch e {
        return "Error: " + e
    }
}

# Write content to a file, creating or overwriting it. JSON args: {path: str, content: str}.
# Requires interactive y/N confirmation before writing.
# Returns success message with byte count on completion.
function Write(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Write[{\"path\": \"...\", \"content\": \"...\"}])"
    }
    path = data.get("path")
    content = data.get("content")
    if path == void || path.len == 0 {
        return "Error: 'path' is required"
    }
    if content == void {
        return "Error: 'content' is required"
    }
    desc = "Write " + content.len + " bytes to " + path
    if not _ConfirmAction("Write", desc) {
        return "(cancelled by user)"
    }
    try {
        fs.writeFile(path, content)
        return "OK: wrote " + content.len + " bytes to " + path
    } catch e {
        return "Error: " + e
    }
}

# Edit a file by exact string replacement. JSON args: {filePath: str, oldString: str, newString: str}.
# Uses exact (non-regex) matching. Verifies oldString appears exactly once before replacing.
# Requires interactive y/N confirmation. Does nothing if oldString is absent or ambiguous.
function Edit(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Edit[{\"filePath\": \"...\", \"oldString\": \"...\", \"newString\": \"...\"}])"
    }
    filePath = data.get("filePath")
    oldStr = data.get("oldString")
    newStr = data.get("newString")
    if filePath == void || filePath.len == 0 {
        return "Error: 'filePath' is required"
    }
    if oldStr == void || oldStr.len == 0 {
        return "Error: 'oldString' is required"
    }
    if newStr == void {
        return "Error: 'newString' is required"
    }
    try {
        if not fs.exists(filePath) {
            return "Error: file not found: " + filePath
        }
        content = fs.readFile(filePath)
        firstPos = content.find(oldStr)
        if firstPos == -1 {
            return "Error: oldString not found in " + filePath
        }
        afterFirst = content.slice(firstPos + oldStr.len)
        secondPos = afterFirst.find(oldStr)
        if secondPos != -1 {
            return "Error: oldString found multiple times in " + filePath + ". Provide more surrounding context."
        }
        desc = "Replace " + oldStr.len + " chars in " + filePath
        if not _ConfirmAction("Edit", desc) {
            return "(cancelled by user)"
        }
        newContent = content.slice(0, firstPos) + newStr + content.slice(firstPos + oldStr.len)
        fs.writeFile(filePath, newContent)
        return "OK: replaced " + oldStr.len + " chars in " + filePath
    } catch e {
        return "Error: " + e
    }
}

# Find files by name pattern using the shell 'find' command. JSON args: {pattern: str, path?: str}.
# Defaults to current directory (".") if path is omitted.
# Results are capped at 200 entries. Uses standard shell glob patterns (e.g., "*.al", "**/*.ts").
function Glob(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Glob[{\"pattern\": \"...\", \"path\": \"...\"}])"
    }
    pattern = data.get("pattern")
    searchPath = data.get("path")
    if searchPath == void {
        searchPath = "."
    }
    if pattern == void || pattern.len == 0 {
        return "Error: 'pattern' is required"
    }
    try {
        safePattern = pattern.replace("'", "'\\''")
        cmd = %"find {searchPath} -name '{safePattern}' -type f 2>/dev/null | head -200"
        result = os.popen(cmd, "r")
        if result.len == 0 {
            return "(no matches)"
        }
        return result
    } catch e {
        return "Error: " + e
    }
}

# Search file contents using the shell 'grep' command. JSON args: {pattern: str, path?: str, output_mode?: str}.
# Defaults to current directory (".") and output_mode "content" (file:line: match).
# Other modes: "files_with_matches" (paths only), "count" (match count per file).
# Results are capped at 200 lines. Uses extended regex syntax (-E via grep -E... actually standard -r).
function Grep(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use Grep[{\"pattern\": \"...\", \"path\": \"...\", \"output_mode\": \"...\"}])"
    }
    pattern = data.get("pattern")
    searchPath = data.get("path")
    if searchPath == void {
        searchPath = "."
    }
    outputMode = data.get("output_mode")
    if outputMode == void {
        outputMode = "content"
    }
    if pattern == void || pattern.len == 0 {
        return "Error: 'pattern' is required"
    }
    try {
        safePattern = pattern.replace("'", "'\\''")
        cmd = ""
        if outputMode == "files_with_matches" {
            cmd = %"grep -rl '{safePattern}' {searchPath} 2>/dev/null | head -200"
        } else if outputMode == "count" {
            cmd = %"grep -rc '{safePattern}' {searchPath} 2>/dev/null | head -200"
        } else {
            cmd = %"grep -rn '{safePattern}' {searchPath} 2>/dev/null | head -200"
        }
        result = os.popen(cmd, "r")
        if result.len == 0 {
            return "(no matches)"
        }
        return result
    } catch e {
        return "Error: " + e
    }
}

# Fetch content from a URL via HTTP GET. JSON args: {url: str}.
# Uses the net module's httpGet (supports HTTPS since SSL was enabled).
#
# Return values:
#   string  — The raw response body (HTML for web pages, JSON for APIs).
#   void    — Network error or connection failure (e.g. no internet, DNS
#             resolution failed, connection refused, request timed out).
#             Caller MUST check for void before using the result.
#   "Error: ..."  — if json.parse fails or url is missing.
function WebFetch(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use WebFetch[{\"url\": \"...\"}])"
    }
    url = data.get("url")
    if url == void || url.len == 0 {
        return "Error: 'url' is required"
    }
    try {
        return net.httpGet(url)
    } catch e {
        return "Error: " + e
    }
}

# Search Wikipedia (Chinese + English) via the MediaWiki API. JSON args: {query: str}.
# Uses curl via os.popen to call the JSON API. Deduplicates results by title.
# Strips HTML tags from snippets. Returns up to 3 numbered results with URL.
# TODO: replace curl with net.httpGet when net module's JSON API handling is ready.
#
# Return values:
#   string  (starts with "1.") — Numbered search results, one per line.
#   string  "Error: no results found"
#           — API was reachable but returned zero results for the query.
#             This is the expected result for gibberish/nonsense queries.
#   string  "Error: network error: cannot reach Wikipedia API"
#           — Could not reach the Wikipedia API (no internet, DNS failure,
#             connection timeout, or the response was not valid JSON).
#             Both zh.wikipedia.org and en.wikipedia.org were tried.
#   string  "Error: invalid JSON arguments ..."  — json.parse failure.
#   string  "Error: 'query' is required"          — missing/empty query.
function WebSearch(args) {
    data = json.parse(args)
    if data == void {
        return "Error: invalid JSON arguments (use WebSearch[{\"query\": \"...\"}])"
    }
    query = data.get("query")
    if query == void || query.len == 0 {
        return "Error: 'query' is required"
    }
    seenTitles = []
    results = []
    hadAnyValidResponse = false
    domains = ["zh", "en"]
    querySafe = query.replace("'", "'\\''")

    for domainIdx : [0, 1] {
        subdomain = domains[domainIdx]
        url = %"https://{subdomain}.wikipedia.org/w/api.php"
        cmd = %"curl -s --connect-timeout 5 -G '{url}' --data-urlencode 'action=query' --data-urlencode 'list=search' --data-urlencode 'srsearch={querySafe}' --data-urlencode 'format=json' --data-urlencode 'srlimit=5'"
        responseJson = os.popen(cmd, "r")
        if responseJson.len == 0 {
            continue
        }
        data = json.parse(responseJson)
        if data == void {
            continue
        }
        if not data.contains("query") {
            continue
        }
        queryData = data["query"]
        if not queryData.contains("search") {
            continue
        }
        hadAnyValidResponse = true
        searchItems = queryData["search"]
        for item : searchItems {
            if results.len >= 3 {
                break
            }
            title = item["title"]
            isNew = true
            for seen : seenTitles {
                if title == seen {
                    isNew = false
                    break
                }
            }
            if not isNew {
                continue
            }
            seenTitles.append(title)
            snippet = StripHtmlTags(item["snippet"])
            pageUrl = %"https://{subdomain}.wikipedia.org/wiki/{title.replace(' ', '_')}"
            entry = title
            if snippet.len > 0 {
                entry = entry + "\n   " + snippet
            }
            entry = entry + "\n   " + pageUrl
            results.append(entry)
        }
    }

    if results.len == 0 {
        if hadAnyValidResponse {
            return "Error: no results found"
        }
        return "Error: network error: cannot reach Wikipedia API"
    }

    output = ""
    idx = 1
    for r : results {
        if output.len > 0 {
            output = output + "\n"
        }
        output = output + idx + ". " + r
        idx = idx + 1
    }
    return output
}

TOOLS = {
    "bash": 'Bash[args] - execute a shell command. JSON: {"command": <str>, "description": <str>}. Example: Bash[{"command": "ls -la", "description": "list files"}]',
    "read": 'Read[args] - read a file. JSON: {"path": <str>}. Example: Read[{"path": "/etc/hosts"}]',
    "write": 'Write[args] - write content to a file. JSON: {"path": <str>, "content": <str>}. Example: Write[{"path": "/tmp/test.txt", "content": "hello"}]',
    "edit": 'Edit[args] - replace text in a file (exact string match, no regex). JSON: {"filePath": <str>, "oldString": <str>, "newString": <str>}. Example: Edit[{"filePath": "/tmp/test.txt", "oldString": "hello", "newString": "world"}]',
    "glob": 'Glob[args] - find files by name pattern. JSON: {"pattern": <str>, "path": <str>}. Example: Glob[{"pattern": "*.al", "path": "./agent/"}]',
    "grep": 'Grep[args] - search file contents. JSON: {"pattern": <str>, "path": <str>, "output_mode": <str>}. Example: Grep[{"pattern": "TODO", "path": "./src/"}]',
    "webfetch": 'WebFetch[args] - fetch a URL. JSON: {"url": <str>}. Example: WebFetch[{"url": "https://example.com"}]',
    "websearch": 'WebSearch[args] - search the web. JSON: {"query": <str>}. Example: WebSearch[{"query": "Eiffel Tower height"}]'
}

# Build the tool documentation string shown to the LLM in the system prompt.
# Iterates the TOOLS dict and renders one "- name - description" line per tool.
# Appends the built-in 'finish' pseudo-tool at the end of the list.
function Docs() {
    result = ""
    for key : TOOLS.keys() {
        if result.len > 0 {
            result = result + "\n"
        }
        result = result + "- " + TOOLS[key]
    }
    if result.len > 0 {
        result = result + "\n"
    }
    result = result + "- finish[answer]            - return the final answer and stop. Example: finish[42]"
    return result
}

# Route an action name (from LLM output) to the corresponding tool function.
# Case-insensitive matching (action names are lowered before comparison).
# 'finish' is a pseudo-tool: returns the arg directly as the final answer.
# Unknown names return a descriptive error string (not thrown as exception).
function Dispatch(name, arg) {
    lcName = name.lower()
    if lcName == "bash" {
        return Bash(arg)
    } else if lcName == "read" {
        return Read(arg)
    } else if lcName == "write" {
        return Write(arg)
    } else if lcName == "edit" {
        return Edit(arg)
    } else if lcName == "glob" {
        return Glob(arg)
    } else if lcName == "grep" {
        return Grep(arg)
    } else if lcName == "webfetch" {
        return WebFetch(arg)
    } else if lcName == "websearch" {
        return WebSearch(arg)
    } else if lcName == "finish" {
        return arg
    } else {
        return "Error from " + name + ": unknown action"
    }
}
