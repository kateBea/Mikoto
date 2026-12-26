-- H shows or hides the driving HUD. Hiding a root element hides its children from drawing and
-- clicks; the behaviour keeps running, so H brings the HUD back while driving goes on.
local HudVisibility = {
    RequireComponent = { "Canvas" },
}

local kRoots = { "Speedometer", "Drive settings", "Readable driving footer", "Readable pedal panel" }

function HudVisibility:Start()
    self.canvas = self.Actor:GetComponent( "Canvas" )
    self.visible = true
    self:Apply()
end

function HudVisibility:Update()
    if Input.GetKeyDown( Key.H ) then
        self.visible = not self.visible
        self:Apply()
    end
end

function HudVisibility:Apply()
    for _, name in ipairs( kRoots ) do
        self.canvas:SetVisible( name, self.visible )
    end
end

return HudVisibility
