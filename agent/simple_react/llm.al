# LLM interface for the ReAct agent.
# Mirrors llm.py from Simple-ReAct-Agent.
# Uses net module for HTTP POST to Ollama API.

import net

OLLAMA_URL = "http://localhost:11434/api/chat"
MODEL = "llama3.2:3b"

function _json_escape(s) {
    s = s.replace("\\", "\\\\")
    s = s.replace("\"", "\\\"")
    s = s.replace("\n", "\\n")
    s = s.replace("\t", "\\t")
    s = s.replace("\r", "\\r")
    return s
}

function _serialize_messages(messages) {
    result = "["
    first = true
    for msg : messages {
        if first == false {
            result = result + ","
        }
        first = false
        role = _json_escape(msg["role"])
        content = _json_escape(msg["content"])
        result = result + "{\"role\":\"" + role + "\",\"content\":\"" + content + "\"}"
    }
    result = result + "]"
    return result
}

function _parse_content(response) {
    marker = "\"content\":\""
    pos = response.find(marker)
    if pos == -1 {
        return ""
    }
    pos = pos + marker.len
    reply = ""
    while pos < response.len {
        c = response[pos]
        if c == "\\" {
            pos = pos + 1
            if pos < response.len {
                esc = response[pos]
                if esc == "n" {
                    reply = reply + "\n"
                } elif esc == "t" {
                    reply = reply + "\t"
                } elif esc == "r" {
                    reply = reply + "\r"
                } elif esc == "\"" {
                    reply = reply + "\""
                } elif esc == "\\" {
                    reply = reply + "\\"
                } else {
                    reply = reply + esc
                }
                pos = pos + 1
            }
        } elif c == "\"" {
            break
        } else {
            reply = reply + c
            pos = pos + 1
        }
    }
    return reply
}

function chat(messages, stop, temperature) {
    payload = "{\"model\":\"" + MODEL
    payload = payload + "\",\"messages\":" + _serialize_messages(messages)
    payload = payload + ",\"stream\":false"
    payload = payload + ",\"options\":{\"temperature\":" + str(temperature)

    if stop.len > 0 {
        payload = payload + ",\"stop\":["
        first = true
        for s : stop {
            if first == false {
                payload = payload + ","
            }
            first = false
            payload = payload + "\"" + _json_escape(s) + "\""
        }
        payload = payload + "]"
    }

    payload = payload + "}}"

    response = net.http_post(OLLAMA_URL, payload, "application/json")

    if response == void {
        return "Error: HTTP request to Ollama at " + OLLAMA_URL + " failed"
    }

    result = _parse_content(response)
    if result.len == 0 {
        return "Error: could not parse LLM response"
    }

    return result
}
