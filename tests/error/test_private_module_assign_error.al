#!al
# Error test: assigning to private module variable from outside
import priv_mod
priv_mod._secret = 999