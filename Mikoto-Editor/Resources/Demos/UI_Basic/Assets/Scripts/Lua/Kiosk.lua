-- A kiosk's panel, driven from Lua: the same class as the C# and C++ kiosks.
local Kiosk = {}

-- Ten clicks light the +1 button up.
local HOT_CLICKS = 10

function Kiosk:Start()
    self.ui = self.Actor:GetComponent( "UiDocument" )
    self.clicks = 0

    if self.ui then
        self.ui:SetString( "language", "Lua" )
    end
end

function Kiosk:Update()
    local ui = self.ui

    if not ui then
        return
    end

    if ui:WasClicked( "add" ) then
        self.clicks = self.clicks + 1
        ui:SetNumber( "clicks", self.clicks )
        ui:SetClass( "add", "hot", self.clicks >= HOT_CLICKS )
    end

    -- Reset is a data event ( data-event-click="reset()" ): queued until taken.
    while ui:TakeEvent( "reset" ) do
        self.clicks = 0
        ui:SetNumber( "clicks", 0 )
        ui:SetClass( "add", "hot", false )
        ui:SetText( "status", "Reset by a data event." )
    end

    if ui:WasClicked( "greet" ) then
        local name = ui:GetValue( "name" )
        ui:SetText( "status", #name > 0 and string.format( "Hello, %s, from Lua!", name ) or "Type a name first." )
    end

    -- The bar fills and empties: a bound value, set every frame.
    ui:SetNumber( "charge", 0.5 + 0.5 * math.sin( Time.Elapsed ) )
end

return Kiosk
