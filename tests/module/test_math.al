# Test math module
import math

# Basic functions
<: math.sqrt(4)
<: "\n"
<: math.pow(2, 3)
<: "\n"
<: math.fabs(-5.0)
<: "\n"

# Trigonometric
<: math.sin(0)
<: "\n"
<: math.cos(0)
<: "\n"

# Rounding
<: math.ceil(3.2)
<: "\n"
<: math.floor(3.8)
<: "\n"
<: math.round(3.5)
<: "\n"
<: math.trunc(3.8)
<: "\n"

# Logarithmic
<: math.log(math.E)
<: "\n"
<: math.log2(8)
<: "\n"
<: math.log10(100)
<: "\n"
<: math.exp(1)
<: "\n"

# Constants
<: math.PI
<: "\n"
<: math.E
<: "\n"

# min/max
<: math.min(3, 7)
<: "\n"
<: math.max(3, 7)
<: "\n"

# random (just verify it returns a float)
<: type(math.random()).name
<: "\n"