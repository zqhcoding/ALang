import os
import json
import _config

function _EscapeShellSingle(s) {
    return s.replace("'", "'\\''")
}

function Chat(messages, stop, temperature) {
    config = _config.GetConfig()
    provider = _config.GetActiveProvider()

    if provider == void {
        return "Error: no active provider configured"
    }

    url = _config.BuildUrl(provider)
    if url == void {
        return "Error: could not build API URL from provider config"
    }

    model = _config.GetActiveModel()
    apiKey = provider["apiKey"]

    body = {}
    body["model"] = model
    body["messages"] = messages
    body["stream"] = false
    body["temperature"] = temperature
    body["max_tokens"] = config["maxTokens"]

    topP = config["topP"]
    if topP != void {
        body["top_p"] = topP
    }

    if stop != void && stop.len > 0 {
        body["stop"] = stop
    }

    bodyJson = json.stringify(body)

    # TODO: replace curl with net.httpPost when headers support is added
    cmd = "curl -s --max-time 120 -X POST '"
    cmd = cmd + _EscapeShellSingle(url) + "' "
    cmd = cmd + "-H 'Content-Type: application/json' "
    if apiKey != void && apiKey.len > 0 {
        cmd = cmd + "-H 'Authorization: Bearer " + _EscapeShellSingle(apiKey) + "' "
    }
    cmd = cmd + "-d '" + _EscapeShellSingle(bodyJson) + "'"

    response = os.popen(cmd)

    if response == void || response.len == 0 {
        return "Error: HTTP request to " + url + " failed"
    }

    parsed = json.parse(response)
    if parsed == void {
        return "Error: could not parse LLM response"
    }

    errorObj = parsed["error"]
    if errorObj != void {
        errorMsg = errorObj["message"]
        if errorMsg == void {
            errorMsg = json.stringify(errorObj)
        }
        return "Error from LLM API: " + errorMsg
    }

    choices = parsed["choices"]
    if choices == void || choices.len == 0 {
        return "Error: empty choices in LLM response"
    }
    message = choices[0]["message"]
    if message == void {
        return "Error: missing message in LLM response"
    }
    content = message["content"]
    if content == void {
        return "Error: missing content in LLM response"
    }

    return content
}
