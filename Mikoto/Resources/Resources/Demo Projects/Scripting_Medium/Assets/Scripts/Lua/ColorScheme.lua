-- Station 7: data in a file of its own ( Unity's ScriptableObject ). Create one from the Content
-- Browser ( Create > Scriptable asset > Color scheme ( Lua ) ); the Warm and Cool files here are two.
local ColorScheme = {
    Kind = "ScriptableAsset",
    Menu = "Color scheme ( Lua )",
    FileName = "Color scheme",
    Properties = {
        Primary = { Default = Color( 1.0, 0.55, 0.2, 1 ), Order = 1 },
        Secondary = { Default = Color( 1.0, 0.85, 0.4, 1 ), Order = 2 },
        PulseSpeed = { Default = 1.5, Tooltip = "Pulses per second.", Order = 3 },
    },
}

return ColorScheme
