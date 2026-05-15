#!al
# Test module initializer syntax

import config { name="production", level=3 }
<: config.name
<: config.debug
<: config.level
