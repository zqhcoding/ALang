# Tool functions for the ReAct agent.
# Mirrors tools.py from Simple-ReAct-Agent.

function calculate(expression) {
    # TODO: no ast module for safe expression evaluation
    #       Python uses ast.parse() with whitelisted operators (ast.Add, ast.Sub, ...);
    #       A-Lang has eval() but it's unsafe (no AST whitelist control).
    print(%"[TODO] calculate({expression})\n")
    return ""
}

function web_search(query) {
    # TODO: no HTTP client; DuckDuckGo search unavailable
    #       Python: with DDGS() as ddgs: hits = list(ddgs.text(query, max_results=2))
    print(%"[TODO] web_search({query})\n")
    return ""
}

TOOLS = {
    "calculate": %"calculate[expression]  - evaluate a math expression. Example: calculate[2**10 + 1889]",
    "web_search": %"web_search[query]      - top web snippets via DuckDuckGo. Example: web_search[Eiffel Tower height]"
}

function docs() {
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

function dispatch(name, arg) {
    if name == "calculate" {
        return calculate(arg)
    } else if name == "web_search" {
        return web_search(arg)
    } else if name == "finish" {
        return arg
    } else {
        return "Error from " + name + ": unknown action"
    }
}
