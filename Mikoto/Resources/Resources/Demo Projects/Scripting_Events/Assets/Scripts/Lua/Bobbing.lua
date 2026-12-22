-- Station 7: moves its actor up and down. LanguageBridge.cs adds it while the game runs.
local Bobbing = {
    Properties = {
        Height = { Default = 0.25, Order = 1 },
        Seconds = { Default = 2.0, Min = 0.1, Order = 2 },
    },
}

function Bobbing:Awake()
    self.start = self.Transform.Position
end

function Bobbing:Update()
    local offset = math.sin( Time.Elapsed * 2.0 * math.pi / self.Seconds ) * self.Height
    self.Transform.Position = self.start + Vector3( 0.0, offset, 0.0 )
end

return Bobbing
