import tests/inherit_test/config_for_test as cfg_mod

class StrategyBase {
    BaseVal = "from_base"

    method MultiModelConfig() {
        return cfg_mod.GetMultiModelConfig()
    }

    method GetName() { return "base" }
    method GetDescription() { return "base strategy" }
}
