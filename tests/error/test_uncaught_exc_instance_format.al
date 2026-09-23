#!al
# Current-state pin for the uncaught top-level report of an `Exception` root
# instance (issue: uncaught report format contract, SPEC 18.1.6).
#
# SPEC 18.1.6: an Exception root instance renders as
# `<filename:lineno:colno>: <message>` -- position once, no class segment.
# Today the uncaught report prints
# `RuntimeError: <filename>:<line>:<col>: <message>`: the message embeds its
# own position (ToString of the exception object) AND gets a `RuntimeError: `
# prefix that belongs to neither the root-Exception row of the 18.1.6 table
# nor the raw-value row.
#
# This guard pins the current shape so any change is deliberate; rewrite the
# patterns when the report layer implements the 18.1.6 contract.
throw Exception("uncaught-root-probe")
