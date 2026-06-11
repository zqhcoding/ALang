import prompts/identity
import prompts/output_format
import prompts/tone
import prompts/tool_usage
import prompts/error_handling
import prompts/security
import prompts/anti_redundancy
import prompts/self_improvement
import ../tools/tools

_TOOL_DOCS = tools.Docs()

DEFAULT_SYSTEM_PROMPT = identity.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n## Available Actions\n\n" + _TOOL_DOCS
DEFAULT_SYSTEM_PROMPT += "\n\n" + output_format.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + tone.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + tool_usage.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + error_handling.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + security.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + anti_redundancy.CONTENT
DEFAULT_SYSTEM_PROMPT += "\n\n" + self_improvement.CONTENT
