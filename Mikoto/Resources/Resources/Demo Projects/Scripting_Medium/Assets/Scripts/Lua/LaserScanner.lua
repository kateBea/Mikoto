-- Station 2: sweeps from side to side and casts a ray along its forward axis ( Physics.Raycast,
-- whose hit comes back as a second result ). The beam stretches to what it hits and the marker
-- sits on the hit point.
local LaserScanner = {
    Properties = {
        SweepDegrees = { Default = 35.0, Tooltip = "Degrees to each side of the start." },
        SweepSpeed = { Default = 0.25, Tooltip = "Sweeps per second." },
        MaxDistance = 12.0,
        BeamName = { Default = "Laser beam / Lua", Header = "Scene" },
        MarkerName = "Laser hit / Lua",
        ReadoutName = "Laser readout / Lua",
    },
}

-- The beam's thickness, and how far in front of the scanner the ray starts ( clear of its collider ).
local kBeamWidth = 0.02
local kMuzzleOffset = 0.45

local function find( name, component )
    local actor = Actor.Find( name )
    return actor and ( component and actor:GetComponent( component ) or actor.Transform )
end

function LaserScanner:Start()
    self.beam = find( self.BeamName )
    self.marker = find( self.MarkerName )
    self.readout = find( self.ReadoutName, "Text" )
    self.startYaw = self.Transform.LocalEulerAngles.Y
end

function LaserScanner:Update()
    local yaw = self.startYaw + self.SweepDegrees * math.sin( Time.Elapsed * self.SweepSpeed * 2 * math.pi )
    self.Transform.LocalEulerAngles = Vector3( 0, yaw, 0 )

    local forward = self.Transform.Forward
    local origin = self.Transform.Position + forward * kMuzzleOffset
    local hit, result = Physics.Raycast( origin, forward, self.MaxDistance )
    local distance = hit and result.Distance or self.MaxDistance

    if self.beam then
        self.beam.Position = origin + forward * ( distance * 0.5 )
        self.beam.Rotation = self.Transform.Rotation
        self.beam.LocalScale = Vector3( kBeamWidth, kBeamWidth, distance * 0.5 )
    end

    if self.marker then
        self.marker.Position = hit and result.Point or origin + forward * self.MaxDistance
    end

    if self.readout then
        self.readout.Value = hit and string.format( "Lua ray hit: %s\n%.2f m", result.Actor and result.Actor.Name or "?", result.Distance ) or "Lua ray: nothing"
    end
end

return LaserScanner
