import ../agent/prompt
import ../agent/prompts/identity
import ../agent/prompts/output_format
import ../agent/prompts/tone
import ../agent/prompts/tool_usage
import ../agent/prompts/error_handling
import ../agent/prompts/security
import ../agent/prompts/anti_redundancy
import ../agent/prompts/self_improvement

passed = 0
failed = 0

function check(name, cond) {
    if cond {
        passed = passed + 1
    } else {
        <: "FAIL: " + name + "\n"
        failed = failed + 1
    }
}

# ==========================================
# 1. Each fragment exports CONTENT as string
# ==========================================
check("identity.CONTENT is string", identity.CONTENT != void && identity.CONTENT.len > 0)
check("output_format.CONTENT is string", output_format.CONTENT != void && output_format.CONTENT.len > 0)
check("tone.CONTENT is string", tone.CONTENT != void && tone.CONTENT.len > 0)
check("tool_usage.CONTENT is string", tool_usage.CONTENT != void && tool_usage.CONTENT.len > 0)
check("error_handling.CONTENT is string", error_handling.CONTENT != void && error_handling.CONTENT.len > 0)
check("security.CONTENT is string", security.CONTENT != void && security.CONTENT.len > 0)
check("anti_redundancy.CONTENT is string", anti_redundancy.CONTENT != void && anti_redundancy.CONTENT.len > 0)
check("self_improvement.CONTENT is string", self_improvement.CONTENT != void && self_improvement.CONTENT.len > 0)

# ==========================================
# 2. Fragment content contains key markers
# ==========================================
check("identity has ALAgent", identity.CONTENT.contains("ALAgent"))
check("output_format has Thought:", output_format.CONTENT.contains("Thought:"))
check("output_format has Action:", output_format.CONTENT.contains("Action:"))
check("tone has backticks", tone.CONTENT.contains("`backticks`"))
check("tool_usage has Read for files", tool_usage.CONTENT.contains("Read for files"))
check("error_handling has try a different approach", error_handling.CONTENT.contains("try a different approach"))
check("security has command injection", security.CONTENT.contains("command injection"))
check("anti_redundancy has Thought:", anti_redundancy.CONTENT.contains("Thought:"))
check("self_improvement has Observation", self_improvement.CONTENT.contains("Observation"))

# ==========================================
# 3. Combined prompt
# ==========================================
prompt = prompt.DEFAULT_SYSTEM_PROMPT
check("combined prompt exists", prompt != void && prompt.len > 0)
check("prompt starts with identity", prompt.startsWith(identity.CONTENT))
check("prompt contains Available Actions", prompt.contains("Available Actions"))
check("prompt contains all sections", prompt.contains("## Output Format"))
check("prompt contains ## Tone and Style", prompt.contains("## Tone and Style"))
check("prompt contains ## Tool Usage", prompt.contains("## Tool Usage"))
check("prompt contains ## Error Handling", prompt.contains("## Error Handling"))
check("prompt contains ## Security", prompt.contains("## Security and Safety"))
check("prompt contains ## Anti-Redundancy", prompt.contains("## Anti-Redundancy"))
check("prompt contains ## Self-Improvement", prompt.contains("## Self-Improvement"))
check("prompt contains finish", prompt.contains("finish["))

# ==========================================
<: "=== " + str(passed) + "/" + str(passed + failed) + " passed ===\n"
