-- Station 3: Y sets the game's time scale to Scale and back to 1. Scaled time ( DeltaTime,
-- Elapsed, FixedUpdate, coroutine waits ) slows down; unscaled time does not.
local TimeControl = {
    Properties = {
        Scale = { Default = 0.5, Range = { 0.05, 1 } },
        ReadoutName = "Time readout / Lua",
    },
}

local kToggleKey = Key.Y

function TimeControl:Start()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.fixedSteps, self.fixedPerSecond, self.window = 0, 0, 0
end

function TimeControl:FixedUpdate()
    self.fixedSteps = self.fixedSteps + 1
end

function TimeControl:Update()
    if Input.GetKeyDown( kToggleKey ) then
        Time.TimeScale = Time.TimeScale < 1 and 1 or self.Scale
    end

    -- A window of one real second.
    self.window = self.window + Time.UnscaledDeltaTime

    if self.window >= 1 then
        self.fixedPerSecond, self.fixedSteps = self.fixedSteps, 0
        self.window = self.window - 1
    end

    if self.readout then
        self.readout.Value = string.format( "Lua  ( Y )\nTimeScale %.2f\nElapsed %.1f s\nUnscaled %.1f s\nFixedUpdate %d per real s",
            Time.TimeScale, Time.Elapsed, Time.UnscaledElapsed, self.fixedPerSecond )
    end
end

return TimeControl
