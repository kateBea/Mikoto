--!strict
-- Station 1: a script with types. "--!strict" on the first line asks for the full check: a
-- misspelled name or a wrong type shows in Compiler Status before Play.
local Turret = {
    Properties = {
        Target = { Type = "Actor", Tooltip = "What to aim at", Order = 1 },
        Barrel = { Type = "Actor", Order = 2 },
        Readout = { Type = "Component", Of = "Text", Order = 3 },
        Range = { Default = 6, Min = 1, Tooltip = "Metres", Order = 4 },
        Interval = { Default = 0.6, Min = 0.1, Tooltip = "Seconds between shots", Order = 5 },
    },
}

-- What an instance has: the class, the engine's Behaviour, the properties and the fields below.
type Turret = typeof( Turret ) & Behaviour & {
    Target: Actor?,
    Barrel: Actor?,
    Readout: Text?,
    Range: number,
    Interval: number,
    Cooldown: number,
    Shots: number,
}

local SHOT_COLOR = Color( 1, 0.55, 0.1, 1 )
local SHOT_SECONDS = 0.08

function Turret.Start( self: Turret )
    self.Cooldown = 0
    self.Shots = 0
end

local function describe( self: Turret, distance: number ): string
    local state = if distance > self.Range then "out of range" else "in range"
    return `{self.Shots} shots\ntarget {string.format( "%.1f", distance )} m, {state}`
end

function Turret.Update( self: Turret )
    local target, barrel = self.Target, self.Barrel

    if not target or not barrel then
        return
    end

    local muzzle = barrel.Transform.Position
    local toTarget = target.Transform.Position - muzzle
    local distance = toTarget.Magnitude
    self.Cooldown -= Time.DeltaTime

    if distance <= self.Range then
        barrel.Transform:LookAt( target.Transform.Position )

        if self.Cooldown <= 0 then
            self.Cooldown = self.Interval
            self.Shots += 1
            Debug.DrawLine( muzzle, target.Transform.Position, SHOT_COLOR, SHOT_SECONDS )
        end
    end

    if self.Readout then
        self.Readout.Value = describe( self, distance )
    end
end

return Turret
