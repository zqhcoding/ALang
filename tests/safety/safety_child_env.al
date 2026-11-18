#!al
# Child fixture: one os.getEnv call so a gated parent run can observe the
# env.read capability decision.
import os

name = "ALANG_SAFETY_PROBE"
print(%"VALUE={os.getEnv(name)}")
