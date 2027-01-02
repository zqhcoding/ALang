#!al
# Child probe of test_array_apply_callback_capability_attrs.al: runs under
# the capability gate and reports the attributes of the CapabilityError a
# denied write raises, once caught directly and once caught after it crossed
# the native call boundary of array.apply.
import array
import fs

function Denied(x) {
    fs.writeFile("cap_denied_probe.txt", "x")
    return x
}

function Describe(e) {
    capability = "<missing>"
    resource = "<missing>"
    try {
        capability = str(e.capability)
    } catch inner {
        capability = "<" + type(inner).name + ">"
    }
    try {
        resource = str(e.resource)
    } catch inner {
        resource = "<" + type(inner).name + ">"
    }
    return type(e).name + " capability=" + capability + " resource=" + resource
}

try {
    fs.writeFile("cap_denied_probe.txt", "x")
    println("direct: NO ERROR")
} catch e {
    println("direct: " + Describe(e))
}

a = array.zeros(2, 2)
try {
    a.apply(Denied)
    println("via apply: NO ERROR")
} catch e {
    println("via apply: " + Describe(e))
}
