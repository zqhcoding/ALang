# Tool functions for the ReAct agent.
# Mirrors tools.py from Simple-ReAct-Agent.

function Calculate(expression) {
    # TODO: no ast module for safe expression evaluation
    #       Python uses ast.parse() with whitelisted operators (ast.Add, ast.Sub, ...);
    #       A-Lang has eval() but it's unsafe (no AST whitelist control).
    print(%"[TODO] Calculate({expression})\n")
    return ""
}

function WebSearch(query) {
    # TODO: no HTTP client; DuckDuckGo search unavailable
    #       Python: with DDGS() as ddgs: hits = list(ddgs.text(query, max_results=2))
    print(%"[TODO] WebSearch({query})\n")
    return ""
}

TOOLS = {
    "calculate": %"Calculate[expression]  - evaluate a math expression. Example: Calculate[2**10 + 1889]",
    "websearch": %"WebSearch[query]      - top web snippets via DuckDuckGo. Example: WebSearch[Eiffel Tower height]"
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
    if name == "calculate" {
        return Calculate(arg)
    } else if name == "websearch" {
        return WebSearch(arg)
    } else if name == "finish" {
        return arg
    } else {
        return "Error from " + name + ": unknown action"
    }
}
