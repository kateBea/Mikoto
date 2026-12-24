-- Station 2: a trigger pad. Walk onto it: OnTriggerEnter lights it and names who came,
-- OnTriggerExit puts it out ( triggers report overlaps instead of colliding ).
local TriggerPad = {
    Properties = {
        LitColor = Color( 0.3, 1.0, 0.4, 1 ),
        ReadoutName = "Pad readout / Lua",
    },
}

function TriggerPad:Start()
    self.renderer = self.Actor:GetComponent( "Renderer" )
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.inside = 0
    self:Show( "Lua pad: empty" )
end

function TriggerPad:OnTriggerEnter( other )
    self.inside = self.inside + 1
    self:Show( "Lua pad: " .. other.Actor.Name .. " came in" )
end

function TriggerPad:OnTriggerExit( other )
    self.inside = math.max( 0, self.inside - 1 )
    self:Show( "Lua pad: " .. other.Actor.Name .. " left" )
end

function TriggerPad:Show( message )
    if self.renderer then
        self.renderer.EmissionColor = self.inside > 0 and self.LitColor or Color.Black
    end

    if self.readout then
        self.readout.Value = message
    end
end

return TriggerPad
