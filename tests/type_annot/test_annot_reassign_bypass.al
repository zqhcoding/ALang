#!al
# Regression guard: plain reassignment bypasses the variable
# annotation. ValidateTypeAnnotation is only invoked from annotated-assign
# paths (compiler.cc:901); a plain `x = value` never consults the stored
# varAnnotations, so an int-annotated variable silently becomes a string.
#
# Desired: the same compile error the initializer form produces
# ("type mismatch for variable 'x': expected 'int' but inferred 'str'").
x : int = 1
x = "hi"
<: "unreachable"
