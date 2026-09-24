#!al
# SPEC 18.1.6 uncaught-report contract for the Exception root instance:
# `<filename:lineno:colno>: <message>` -- position once, no class segment.
#
# The report used to print
#   RuntimeError: <file>:<line>:<col>: <file>:<line>:<col>: <message>
# (RuntimeError prefix + position duplicated via ToString of the exception
# value); the report layer now renders from the original ExceptionInfo and
# keeps the empty class name of root-Exception throws.
throw Exception("uncaught-root-probe")
// EXIT_CODE=1
uncaught-root-probe
