function GetMultiModelConfig() {
    return "multi_model_config_result"
}

function GetConfig() {
    return {"defaultProvider": "test", "defaultModel": "test-model"}
}

# Add a function that confirms the calling context
function WhoCalledMe() {
    return "from_config_module"
}
