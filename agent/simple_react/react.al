# Inner ReAct loop: one user turn -> Thought/Action/Observation cycles -> answer.
# Mirrors react.py from Simple-ReAct-Agent.

import llm
import tools

_TOOL_DOCS = tools.docs()
SYSTEM_PROMPT = %"You are a ReAct agent. Answer questions by interleaving short Thoughts and Actions.\n\nAvailable actions:\n{_TOOL_DOCS}\n\nOUTPUT FORMAT (every assistant message must follow this exactly):\nThought: <one short sentence of reasoning>\nAction: <action_name>[<input>]\n\nAfter writing one Action, STOP. The environment will reply with an Observation as a user message. Then continue with another Thought / Action. When you have the final answer, use finish[...].\n\nIf a tool can answer part of a question, use it first instead of answering from memory.\n\nIf an Observation starts with 'Error from', treat it as feedback: analyze what went wrong and try a different Action. Do not finish[Error] on the first failure."

function parse_action(text) {
    # TODO: no regex; using find/slice instead of
    #       re.compile(r"Action:\s*(\w+)\s*\[(.*?)\]", re.DOTALL).search()
    action_pos = text.find("Action:")
    if action_pos == -1 {
        return [text.trim(), void, void]
    }

    thought = text.slice(0, action_pos).trim()
    # TODO: no regex; using startswith/slice instead of
    #       re.sub(r"^\s*Thought:\s*", "", thought, count=1).strip()
    if thought.startswith("Thought:") {
        thought = thought.slice(8).trim()
    }

    after_action = text.slice(action_pos + 7).trim()

    bracket_open = after_action.find("[")
    if bracket_open == -1 {
        return [thought, after_action, ""]
    }

    name = after_action.slice(0, bracket_open).trim()
    bracket_close = after_action.find("]")
    if bracket_close != -1 && bracket_close > bracket_open {
        arg = after_action.slice(bracket_open + 1, bracket_close).trim()
    } else {
        arg = ""
    }

    return [thought, name, arg]
}

function agent_turn(messages, max_steps) {
    step = 1
    while step <= max_steps {
        reply = llm.chat(messages, ["Observation:"], 0.0)
        messages.append({"role": "assistant", "content": reply})

        parsed = parse_action(reply)
        thought = parsed[0]
        action_name = parsed[1]
        arg = parsed[2]

        <: %"[step {step}] thought: {thought}\n"

        if action_name == void {
            <: %"[step {step}] (no action - using reply as final)\n"
            if thought.len > 0 {
                return thought
            }
            return reply.trim()
        }

        <: %"[step {step}] action:  {action_name}[{arg}]\n"

        if action_name == "finish" {
            return arg
        }

        try {
            observation = tools.dispatch(action_name, arg)
        } catch exc {
            observation = "Error from " + action_name + ": " + exc
        }

        preview = observation
        if observation.len > 120 {
            preview = observation.slice(0, 120) + "..."
        }
        <: %"[step {step}] observ:  {preview}\n"

        messages.append({"role": "user", "content": "Observation: " + observation})
        step = step + 1
    }

    return "(stopped: max_steps reached without finish)"
}
