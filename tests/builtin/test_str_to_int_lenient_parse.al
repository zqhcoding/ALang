#!al
# Current-state pin for the lenient string->int parse (design review item:
# atoi-family semantics vs the strict-parse industry norm).
#
# SPEC 18.6 documents adaptive prefixes ("0x" hex, "0" octal, decimal) but
# does NOT specify trailing-garbage handling or partial-prefix handling.
# Current behavior (pinned):
#   - int("12abc") == 12        trailing garbage silently ignored
#   - int("0o17")  == 0         unknown prefix silently truncates to 0
#   - int("0755")  == 493       implicit octal on decimal-looking strings
#                               (classic permissions footgun; Python's
#                               int("0755") == 755 and rejects "0o17")
# Strict alternatives (raise ValueError on trailing garbage / unknown prefix)
# are the industry norm (Python int, Go strconv); the design review decides
# whether ALang keeps the lenient parse. Rewrite this pin when decided.

assert(int("12abc") == 12, "pinned: trailing garbage ignored")
assert(int("0o17") == 0, "pinned: unknown prefix truncates silently")
assert(int("0755") == 493, "pinned: leading-0 octal semantics")
<: "PASS: lenient str->int parse pinned"
