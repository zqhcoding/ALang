# LLM interface for the ReAct agent.
# Mirrors llm.py from Simple-ReAct-Agent.

# TODO: no HTTP client; needs httpx.post() equivalent
#       Cannot call Ollama API from A-Lang without HTTP support.
OLLAMA_URL = "http://localhost:11434/api/chat"
MODEL = "llama3.2:3b"

function chat(messages, stop, temperature) {
    # TODO: no HTTP client; replace with actual HTTP POST to OLLAMA_URL
    #       Python: response = httpx.post(OLLAMA_URL, json=payload, timeout=120)
    #              return response.json()["message"]["content"]
    print(%"[TODO] chat() called with {messages.len} messages\n")
    if stop.len > 0 {
        print(%"[TODO] stop sequences: {stop}\n")
    }
    print(%"[TODO] temperature: {temperature}\n")
    return %"Thought: This is a placeholder response.\nAction: finish[placeholder answer]"
}
