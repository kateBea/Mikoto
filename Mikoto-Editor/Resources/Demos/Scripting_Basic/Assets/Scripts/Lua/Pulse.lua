-- Station 5: its Properties show in the Inspector. Select the cube during Play and edit them: the
-- cube follows at once.
local Pulse = {
    RequireComponent = { "Renderer" },
    Properties = {
        Tint = { Default = Color( 0.2, 0.45, 0.95, 1 ), Header = "Look", Order = 1 },
        Label = { Default = "Lua", Tooltip = "Text shown above the cube.", Order = 2 },
        Speed = { Default = 2.0, Range = { 0, 10 }, Header = "Motion", Order = 3 },
        Amplitude = { Default = 0.2, Range = { 0, 0.5 }, Order = 4 },
        Glow = { Default = true, Order = 5 },
    },
}

function Pulse:Start()
    self.renderer = self.Actor:GetComponent( "Renderer" )
    local label = self.Transform:Find( "Label" )
    self.label = label and label.Actor:GetComponent( "Text" )
    self.scale = self.Transform.LocalScale
end

function Pulse:Update()
    local wave = math.sin( Time.Elapsed * self.Speed )
    self.Transform.LocalScale = self.scale * ( 1 + self.Amplitude * wave )
    self.renderer.Color = self.Tint

    local glow = self.Glow and ( 0.5 + 0.5 * wave ) or 0
    self.renderer.EmissionColor = Color( self.Tint.R * glow, self.Tint.G * glow, self.Tint.B * glow, 1 )

    if self.label then
        self.label.Value = self.Label
    end
end

return Pulse
