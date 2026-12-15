-- Moves the actor with TFGH, Space and X while Play runs, logging each key it reads.
local Player3 = {
    Properties = {
        Speed = { Default = 20.0, Tooltip = "Metres per second." },
    },
}

-- Each binding: the key and the direction it moves the actor.
local kBindings = {
    { key = Key.T, name = "T", direction = Vector3( 0, 0, -1 ) },
    { key = Key.G, name = "G", direction = Vector3( 0, 0, 1 ) },
    { key = Key.F, name = "F", direction = Vector3( -1, 0, 0 ) },
    { key = Key.H, name = "H", direction = Vector3( 1, 0, 0 ) },
    { key = Key.Space, name = "Space", direction = Vector3( 0, 1, 0 ) },
    { key = Key.X, name = "X", direction = Vector3( 0, -1, 0 ) },
}

function Player3:Start()
    Debug.Log( string.format( "Hello from Player3: my actor is '%s'", self.Actor.Name ) )
    Debug.LogWarning( "Player3 shows a warning too" )
    Debug.LogError( "and an error, to show the Console's levels" )
end

function Player3:Update()
    local step = self.Speed * Time.DeltaTime
    local position = self.Transform.LocalPosition

    for _, binding in ipairs( kBindings ) do
        if Input.GetKey( binding.key ) then
            Debug.Log( "Pressed " .. binding.name )
            position = position + binding.direction * step
        end
    end

    self.Transform.LocalPosition = position
end

return Player3
