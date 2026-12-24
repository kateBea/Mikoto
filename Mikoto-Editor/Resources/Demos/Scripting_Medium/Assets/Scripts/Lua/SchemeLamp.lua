-- Station 7: lights its cube from a ColorScheme asset, picked in the Inspector. Two lamps run the
-- same behaviour with different assets; changing an asset changes every lamp that uses it.
local SchemeLamp = {
    RequireComponent = { "Renderer" },
    Properties = {
        Scheme = { Type = "ScriptableAsset", Of = "ColorScheme" },
    },
}

function SchemeLamp:Start()
    self.renderer = self.Actor:GetComponent( "Renderer" )
end

function SchemeLamp:Update()
    local scheme = self.Scheme

    if not scheme then
        return
    end

    local blend = 0.5 + 0.5 * math.sin( Time.Elapsed * scheme.PulseSpeed * 2 * math.pi )
    local color = Color.Lerp( scheme.Primary, scheme.Secondary, blend )
    self.renderer.Color = color
    self.renderer.EmissionColor = Color( color.R * 0.6, color.G * 0.6, color.B * 0.6, 1 )
end

return SchemeLamp
