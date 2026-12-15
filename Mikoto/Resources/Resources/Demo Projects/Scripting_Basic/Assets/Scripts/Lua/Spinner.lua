-- Station 2: turns about the up axis and bobs up and down, at speeds per second, so it moves the
-- same at any frame rate ( Time.DeltaTime ).
local Spinner = {
    Properties = {
        DegreesPerSecond = { Default = 90.0, Tooltip = "Degrees per second about the up axis." },
        BobHeight = { Default = 0.25, Tooltip = "Metres up and down from where it started." },
        BobFrequency = { Default = 0.5, Tooltip = "Bobs per second." },
    },
}

function Spinner:Start()
    self.start = self.Transform.LocalPosition
end

function Spinner:Update()
    self.Transform:Rotate( Vector3( 0, self.DegreesPerSecond * Time.DeltaTime, 0 ) )

    -- Time.Elapsed is scaled seconds since Play started: a sine of it bobs smoothly.
    local height = self.BobHeight * math.sin( Time.Elapsed * self.BobFrequency * 2 * math.pi )
    self.Transform.LocalPosition = self.start + Vector3( 0, height, 0 )
end

return Spinner
