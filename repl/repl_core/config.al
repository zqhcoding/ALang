#!al
# REPL configuration constants and settings

REPL_VERSION = "0.1.0"
REPL_NAME = "A-Lang REPL"

# Prompt strings
REPL_PROMPT = "alang> "
REPL_CONTINUE_PROMPT = "  ...> "

# Welcome message
REPL_WELCOME_MSG = "Welcome to A-Lang REPL v0.1.0"
REPL_WELCOME_DETAIL = "Type /help for commands, /quit to exit"

# Exit message
REPL_EXIT_MSG = "Goodbye from A-Lang REPL!"

# Maximum history entries to track
REPL_MAX_HISTORY = 100

# REPL commands list
REPL_COMMANDS = ["help", "quit", "history", "clear", "version", "about"]

# Help text
REPL_HELP_TEXT = [
    "A-Lang REPL Commands:",
    "  /help      - Show this help message",
    "  /quit      - Exit the REPL",
    "  /history   - Show command history",
    "  /clear     - Clear history and reset state",
    "  /version   - Show REPL version",
    "  /about     - Show about information",
    "",
    "Notes:",
    "  - Enter A-Lang expressions to evaluate them",
    "  - eval() is used internally to evaluate expressions",
    "  - Results are displayed after each input",
    "  - Previous results tracked as history entries"
]

REPL_ABOUT_TEXT = [
    "A-Lang REPL v0.1.0",
    "A Read-Eval-Print Loop for the A-Lang programming language.",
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
    "  - readline() for raw string input",
    "",
    "Type /help for a list of REPL commands."
]
