import stale_layout_mod.Base

class Derived(Base) {
  z = 5
}

function Read(o, name) {
  try {
    return str(getattr(o, name))
  } catch e {
    return "<missing>"
  }
}

d = Derived()
r = d.F()
print("F=" + str(r) + " w=" + Read(d, "w") + " z=" + Read(d, "z"))
