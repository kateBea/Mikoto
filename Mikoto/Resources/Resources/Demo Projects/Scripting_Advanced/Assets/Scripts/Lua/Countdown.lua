-- Station 4: G counts down in a coroutine ( coroutine.yield( WaitForSeconds( 1 ) ) ). Pressing
-- G again stops the running one ( StopCoroutine ) and starts a new one. After "Go!" it waits
-- for H ( WaitUntil ).
local Countdown = {
    Properties = {
        From = { Default = 3, Type = "Int" },
        ReadoutName = "Countdown readout / Lua",
    },
}

function Countdown:Start()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self:Show( "Lua: press G" )
end

function Countdown:Update()
    if not Input.GetKeyDown( Key.G ) then
        return
    end

    if self.routine then
        self:StopCoroutine( self.routine )
    end

    self.routine = self:StartCoroutine( function()
        for count = self.From, 1, -1 do
            self:Show( "Lua: " .. count )
            coroutine.yield( WaitForSeconds( 1 ) )
        end

        self:Show( "Lua: Go!\nhold H" )
        coroutine.yield( WaitUntil( function() return Input.GetKey( Key.H ) end ) )
        self:Show( "Lua: done\n( coroutine )" )
    end )
end

function Countdown:Show( text )
    if self.readout then
        self.readout.Value = text
    end
end

return Countdown
