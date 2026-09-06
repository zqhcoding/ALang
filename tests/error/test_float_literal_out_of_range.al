#!al
# Test: float literal magnitude beyond double range is a compile error
# (ParseFloatLiteralOrDie — std::stod out_of_range must not escape).
x = 1e999
