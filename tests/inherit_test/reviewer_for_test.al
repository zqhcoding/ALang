import tests/inherit_test/config_for_test as cfg_mod

class StrategyBase {
    BaseVal = "from_base"

    method MultiModelConfig() {
        return cfg_mod.GetMultiModelConfig()
    }

    method GetName() { return "base" }
}

class Reviewer(StrategyBase) {
    method ExecuteChat(messages, stop, temperature) {
        extern cfg_mod
        cfg = cfg_mod.GetMultiModelConfig()
        return cfg
    }

    method GetName() {
        return "reviewer"
    }
}
