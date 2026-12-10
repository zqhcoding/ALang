# The weak modifier and property accessors are mutually exclusive (compile
# error in either declaration order), and the reserved implementation name
# double-use is rejected. (issue: class property accessors)
class WeakAfter {
    property tag {
        get { return tag }
    }
    weak tag
}
