-- Station 1: the turret's target goes round, in and out of range.
local Circler = {
    Properties = {
        Center = { Default = Vector3( 0, 1.5, 0 ), Order = 1 },
        Radius = { Default = Vector2( 3.2, 2.2 ), Order = 2 },
        Seconds = { Default = 7, Min = 0.5, Order = 3 },
    },
}

function Circler:Update()
    local angle = Time.Elapsed * 2 * math.pi / self.Seconds
    local offset = Vector3( math.cos( angle ) * self.Radius.X, math.sin( angle * 2 ) * 0.3, math.sin( angle ) * self.Radius.Y )
    self.Transform.Position = self.Center + offset
end

return Circler
