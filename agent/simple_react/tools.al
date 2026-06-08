# Tool functions for the ReAct agent.
# Mirrors tools.py from Simple-ReAct-Agent.

import os
import json

function Calculate(expression) {
    try {
        r = eval(expression)
        return str(r)
    } catch e {
        return "Error: " + e
    }
}

function WebSearch(query) {
    # TODO: replace with net.httpGet when net module supports SSL (see CLAUDE.md)
    queryEncoded = query.replace("'", "%27")
    queryEncoded = queryEncoded.replace(" ", "%20")
    url = %"https://en.wikipedia.org/w/api.php?action=opensearch&search={queryEncoded}&limit=3&format=json"
    cmd = %"curl -s --connect-timeout 5 '{url}'"
    responseJson = os.popen(cmd, "r")
    if responseJson.len == 0 {
        return "Error: WebSearch request failed"
    }
    data = json.parse(responseJson)
    if data == void || data.len < 2 {
        return "Error: no results found"
    }
    titles = data[1]
    snippets = data[2]
    urls = data[3]
    result = ""
    idx = 1
    for title : titles {
        result = result + idx + ". " + title + "\n"
        if idx <= snippets.len {
            snippet = snippets[idx - 1]
            if snippet.len > 0 {
                result = result + "   " + snippet + "\n"
            }
        }
        if idx <= urls.len {
            result = result + "   " + urls[idx - 1] + "\n"
        }
        idx = idx + 1
    }
    result = result.trim()
    if result.len == 0 {
        return "Error: no results found"
    }
    return result
}

TOOLS = {
    "calculate": %"Calculate[expression]  - evaluate a math expression. Example: Calculate[2**10 + 1889]",
    "websearch": %"WebSearch[query]      - search the web via Wikipedia. Example: WebSearch[Eiffel Tower height]"
}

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

function Dispatch(name, arg) {
    lcName = name.lower()
    if lcName == "calculate" {
        return Calculate(arg)
    } else if lcName == "websearch" {
        return WebSearch(arg)
    } else if lcName == "finish" {
        return arg
    } else {
        return "Error from " + name + ": unknown action"
    }
}
