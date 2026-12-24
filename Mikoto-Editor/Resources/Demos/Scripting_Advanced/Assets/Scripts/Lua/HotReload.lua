-- Station 6: edit this file during Play ( change Message's default or the colour below ) and
-- save. The editor reloads the class in place: the running behaviour keeps its fields, so Count
-- goes on from where it was.
local HotReload = {
    Properties = {
        Message = "Edit HotReload.lua during Play",
        Count = { Default = 0, Type = "Int", Tooltip = "Counts seconds; kept across reloads." },
        ReadoutName = "Reload readout / Lua",
    },
}

function HotReload:Start()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.renderer = self.Actor:GetComponent( "Renderer" )
    self.second = 0
end

function HotReload:Update()
    self.second = ( self.second or 0 ) + Time.DeltaTime

    if self.second >= 1 then
        self.second = self.second - 1
        self.Count = self.Count + 1
    end

    -- Change this colour and save during Play.
    if self.renderer then
        self.renderer.EmissionColor = Color( 0.1, 0.22, 0.48, 1 )
    end

    if self.readout then
        self.readout.Value = "Lua: " .. self.Message .. "\ncount " .. self.Count
    end
end

return HotReload
