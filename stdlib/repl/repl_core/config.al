#!al
# REPL configuration constants and settings.

REPL_VERSION = "0.2.0"
REPL_NAME = "ALang REPL"

# Prompt strings: AL > for a fresh statement, ...> while a statement is
# still open (bracket depth, string, or trailing operator).
REPL_PROMPT = "AL > "
REPL_CONTINUE_PROMPT = "  ...> "

# Welcome message
REPL_WELCOME_MSG = %"Welcome to ALang REPL v{REPL_VERSION}"
REPL_WELCOME_DETAIL = "Type /help for commands, /quit to exit"

# Exit message
REPL_EXIT_MSG = "Goodbye from ALang REPL!"

# History entries kept in memory and on disk (the file keeps the newest).
REPL_MAX_HISTORY = 1000

REPL_COMMANDS = ["help", "quit", "history", "clear", "version", "about"]

# Help text
REPL_HELP_TEXT = [
    "ALang REPL Commands:",
    "  /help      - Show this help message",
    "  /quit      - Exit the REPL (Ctrl-D on an empty line also exits)",
    "  /history   - Show input history",
    "  /clear     - Clear history and reset state",
    "  /version   - Show REPL version",
    "  /about     - Show about information",
    "",
    "Editing keys (interactive terminal):",
    "  Up/Down    - walk the input history (prefix-aware)",
    "  Left/Right, Home/End, Backspace/Delete - cursor editing",
    "  Ctrl-A/E   - line start / line end",
    "  Ctrl-K/U/W - kill to end / kill line / kill word",
    "  Ctrl-C     - abort the current input",
    "  Ctrl-D     - exit on an empty line, delete otherwise",
    "  Ctrl-L     - clear the screen",
    "  Tab        - complete keywords, builtins, commands, session names",
    "",
    "Multi-line input: a statement left open (brace, bracket, string, or a",
    "  trailing operator) moves the prompt to ...> until it closes. A line",
    "  ending in a backslash joins the next line directly (shell-style);",
    "  the backslash-newline pair is deleted before evaluation. Inside a",
    "  string or comment a trailing backslash is content, not a request."
]

REPL_ABOUT_TEXT = [
    %"ALang REPL v{REPL_VERSION}",
    "A Read-Eval-Print Loop for the ALang programming language.",
    "",
    "Language features available in this REPL:",
    "  - Arithmetic operations (+, -, *, /, %)",
    "  - String operations (concatenation, f-string)",
    "  - Array operations (creation, indexing, iteration)",
    "  - Function definitions and calls",
    "  - Class definitions and object creation",
    "  - Module imports",
    "  - Control flow (if/else, while, for-in, break/continue)",
    "  - eval() for dynamic expression evaluation",
    "",
    "In an interactive terminal the input is a raw-mode line editor with",
    "  history recall, cursor editing, and Tab completion; multi-line",
    "  statements continue at the ...> prompt.",
    "",
    "Type /help for a list of REPL commands."
]
