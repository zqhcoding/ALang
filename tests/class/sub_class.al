import config as cfg

class StrategyBase {
    method MultiModelConfig() {
        return cfg.GetMultiModelConfig()
    }
}

class SubClass(StrategyBase) {
    method Execute(messages, stop, temperature) {
        extern cfg
        return cfg.GetMultiModelConfig()
    }
}
