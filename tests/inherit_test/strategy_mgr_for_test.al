import tests/inherit_test/config_for_test as my_config
import tests/inherit_test/reviewer_for_test

_activeEntry = reviewer_for_test.Reviewer()

function ExecuteChat(messages, stop, temperature) {
    extern _activeEntry
    return _activeEntry.ExecuteChat(messages, stop, temperature)
}

# Add a function that could conflict if cfg_mod resolves here
function TestFromManager() {
    return "from_strategy_mgr"
}
