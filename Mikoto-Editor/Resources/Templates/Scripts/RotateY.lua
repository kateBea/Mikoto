-- Turns the actor about its up axis.
local RotateY = {
    Properties = {
        Speed = { Default = 90.0, Tooltip = "Degrees per second." },
    },
}

function RotateY:Update()
    self.Transform:Rotate( Vector3( 0, self.Speed * Time.DeltaTime, 0 ) )
end

return RotateY
