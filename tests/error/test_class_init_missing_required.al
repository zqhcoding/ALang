#!al
# Sequential initializer with no value for an attribute that has no default
# value: compilation must fail pointing at the call expression.
class Conn {
    host
    port = 0
}
c = Conn()
