-- Moves a point or spot light in a small orbit, pulses its intensity and range and, for a spot,
-- sweeps its cone ( Sponza's 15,000 lights test clustered culling with it ). Each light keeps
-- its own motion; the light's position gives it a repeatable phase.
local ClusteredLightMotion = {
    Properties = {
        MotionSpeed = { Default = 0.8, Tooltip = "Radians per second along the orbit." },
        OrbitRadius = { Default = 0.22, Tooltip = "Metres across the orbit's X and Z." },
        BobHeight = { Default = 0.15, Tooltip = "Metres up and down." },
        PulseAmount = { Default = 0.3, Tooltip = "How far the intensity dips, as a share of it." },
    },
}

function ClusteredLightMotion:Start()
    -- Components once, not 15,000 lookups a frame.
    self.light = self.Actor:GetComponent( "Light" )
    self.origin = self.Transform.LocalPosition

    if self.light == nil or self.light.Type == LightType.Directional then
        self.light = nil
        return
    end

    self.spot = self.light.Type == LightType.Spot
    self.initialIntensity = self.light.Intensity
    self.initialRange = self.light.Range
    self.elapsed = 0.0

    -- A phase and speed from the position, independent of actor ids.
    local origin = self.origin
    self.phase = origin.X * 1.37 + origin.Z * 0.73 + origin.Y * 0.31
    self.angularSpeed = self.MotionSpeed * ( 0.75 + 0.25 * math.sin( self.phase * 2.1 ) )
    self.initialOffset = Vector3( math.cos( self.phase ), math.sin( self.phase * 1.3 ), math.sin( self.phase ) )
end

function ClusteredLightMotion:Update()
    local light = self.light

    if light == nil then
        return
    end

    self.elapsed = self.elapsed + Time.DeltaTime
    local angle = self.elapsed * self.angularSpeed + self.phase
    local origin = self.origin
    local offset = self.initialOffset

    -- The initial offset is taken away, so the light starts where it was placed; the most it moves
    -- is twice each amplitude.
    self.Transform.LocalPosition = Vector3(
        origin.X + self.OrbitRadius * ( math.cos( angle ) - offset.X ),
        origin.Y + self.BobHeight * ( math.sin( angle * 1.3 ) - offset.Y ),
        origin.Z + self.OrbitRadius * ( math.sin( angle ) - offset.Z ) )
    light.Intensity = self.initialIntensity * ( 1.0 - self.PulseAmount * 0.5 + self.PulseAmount * 0.5 * math.sin( angle * 1.7 ) )

    -- A changing range tests culling updates as well as moving centres.
    light.Range = self.initialRange * ( 0.9 + 0.1 * math.sin( angle * 0.7 ) )

    -- Cones sweep while they keep pointing at the ground.
    if self.spot then
        light.Direction = Vector3( 0.45 * math.sin( angle ), -1.0, 0.45 * math.cos( angle ) )
    end
end

return ClusteredLightMotion
