# Reserved accessor implementation prefixes: user methods named __get_*/__set_*
# are rejected (they would collide with or shadow the hidden accessor methods
# the property declaration synthesizes). (issue: class property accessors)
class Reserved {
    function __get_name() {
        return 1
    }
}
