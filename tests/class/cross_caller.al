import config as local_config
import sub_class

_entry = sub_class.SubClass()

function Execute(messages, stop, temperature) {
    extern _entry
    return _entry.Execute(messages, stop, temperature)
}
