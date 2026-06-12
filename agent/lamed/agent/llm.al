import net
import json
import _config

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
    if model == void || model.len == 0 {
        return "Error: no active model configured"
    }

    apiKey = provider.get("apiKey")

    body = {}
    body["model"] = model
    body["messages"] = messages
    body["stream"] = false
    body["temperature"] = temperature
    maxTokens = void
    if config.has("maxTokens") { maxTokens = config["maxTokens"] }
    if maxTokens != void {
        body["max_tokens"] = maxTokens
    }

    topP = void
    if config.has("topP") { topP = config["topP"] }
    if topP != void {
        body["top_p"] = topP
    }

    if stop != void && stop.len > 0 {
        body["stop"] = stop
    }

    bodyJson = json.stringify(body)

    headers = {}
    headers["Content-Type"] = "application/json"
    if apiKey != void && apiKey.len > 0 {
        headers["Authorization"] = "Bearer " + apiKey
    }

    response = net.httpPost(url, bodyJson, headers)
    if response == void {
        return "Error: HTTP request to " + url + " failed"
    }

    parsed = json.parse(response)
    if parsed == void {
        return "Error: could not parse LLM response"
    }

    errorObj = parsed.get("error")
    if errorObj != void {
        errorMsg = errorObj.get("message")
        if errorMsg == void {
            errorMsg = json.stringify(errorObj)
        }
        return "Error from LLM API: " + errorMsg
    }

    choices = parsed.get("choices")
    if choices == void || choices.len == 0 {
        return "Error: empty choices in LLM response"
    }
    message = choices[0].get("message")
    if message == void {
        return "Error: missing message in LLM response"
    }
    content = message.get("content")
    if content == void {
        return "Error: missing content in LLM response"
    }

    return content
}
