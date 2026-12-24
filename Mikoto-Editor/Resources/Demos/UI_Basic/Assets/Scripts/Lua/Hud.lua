-- The HUD, driven from Lua: time, frame rate and a pulsing bar, all through the document's data
-- model ( {{time}}, {{fps}}, data-style-width ).
local Hud = {}

-- The frame rate is averaged over this many seconds.
local FPS_WINDOW = 0.5

function Hud:Start()
    self.ui = self.Actor:GetComponent( "UiDocument" )
    self.frames = 0
    self.since = 0
end

function Hud:Update()
    local ui = self.ui

    if not ui then
        return
    end

    ui:SetString( "time", string.format( "%.1f s", Time.Elapsed ) )

    self.frames = self.frames + 1
    self.since = self.since + Time.UnscaledDeltaTime

    if self.since >= FPS_WINDOW then
        ui:SetNumber( "fps", math.floor( self.frames / self.since + 0.5 ) )
        self.frames = 0
        self.since = 0
    end

    ui:SetNumber( "energy", 0.5 + 0.5 * math.sin( Time.Elapsed * 2 ) )
end

return Hud
