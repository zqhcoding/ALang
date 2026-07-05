#!al
# Test module-level private access restriction
import modules/private_module

# Public access should work
<: %"public_name = {private_module.public_name}\n"
<: %"public_func() = {private_module.PublicFunc()}\n"
<: %"get_secret() = {private_module.GetSecret()}\n"
<: %"get_id() = {private_module.GetId()}\n"

# Cross-module assignment to public variable (Feature 1)
private_module.public_name = "world"
<: %"public_name after = {private_module.public_name}\n"
assert(private_module.public_name == "world")

<: "PASS: module private access (public members work)\n"