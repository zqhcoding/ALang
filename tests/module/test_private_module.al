#!al
# Test module-level private access restriction
import modules/private_module

# Public access should work
<: %"public_name = {private_module.public_name}\n"
<: %"public_func() = {private_module.public_func()}\n"
<: %"get_secret() = {private_module.get_secret()}\n"

# Set via public function
private_module.set_secret("updated")
<: %"get_secret() after set = {private_module.get_secret()}\n"

<: "PASS: module private access (public members work)\n"