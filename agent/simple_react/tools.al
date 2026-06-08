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

function StripHtmlTags(s) {
    result = s.replace("<span class=\"searchmatch\">", "")
    result = result.replace("</span>", "")
    result = result.replace("<span >", "")
    return result
}

function WebSearch(query) {
    # TODO: replace with net.httpGet when net module supports SSL (see CLAUDE.md)
    seenTitles = []
    results = []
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
        return "Error: no results found"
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
