#!al
# Named initializer that omits a value for an attribute without a default:
# compilation must fail pointing at the call expression.
class Conn {
    host
    port = 0
}
c = Conn(port=80)
