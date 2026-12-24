-- Station 4: N writes to the Console at each level ( Debug.Log, LogWarning, LogError ); print
-- goes to the Console too.
local Greeter = {}

function Greeter:Update()
    if not Input.GetKeyDown( Key.N ) then
        return
    end

    Debug.Log( string.format( "Lua says hello from %s at %.1f s", self.Actor.Name, Time.Elapsed ) )
    Debug.LogWarning( "Lua: a warning, in yellow" )
    Debug.LogError( "Lua: an error, in red ( nothing is wrong )" )
end

return Greeter
