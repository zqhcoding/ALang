import ../agent/core

msgs = []
msgs.append({"role": "system", "content": "You are a helpful assistant."})
msgs.append({"role": "user", "content": "say hi"})

try {
    result = core.AgentTurn(msgs, 2)
    <: "result: " + result + chr(10)
} catch e {
    <: "caught: " + e + chr(10)
}
