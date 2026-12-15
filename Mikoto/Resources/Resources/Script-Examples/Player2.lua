-- Moves the actor with IJKL while Play runs, logging each key it reads.
local Player2 = {
    Properties = {
        Speed = { Default = 20.0, Tooltip = "Metres per second." },
    },
}

-- Each binding: the key and the direction it moves the actor.
local kBindings = {
    { key = Key.I, name = "I", direction = Vector3( 0, 0, -1 ) },
    { key = Key.K, name = "K", direction = Vector3( 0, 0, 1 ) },
    { key = Key.J, name = "J", direction = Vector3( -1, 0, 0 ) },
    { key = Key.L, name = "L", direction = Vector3( 1, 0, 0 ) },
}

function Player2:Start()
    Debug.Log( string.format( "Hello from Player2: my actor is '%s'", self.Actor.Name ) )
end

function Player2:Update()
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

return Player2
