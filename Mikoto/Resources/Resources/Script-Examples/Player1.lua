-- Moves the actor with the arrow keys while Play runs, logging each key it reads.
local Player1 = {
    Properties = {
        Speed = { Default = 20.0, Tooltip = "Metres per second." },
    },
}

-- Each binding: the key and the direction it moves the actor.
local kBindings = {
    { key = Key.UpArrow, name = "UpArrow", direction = Vector3( 0, 0, -1 ) },
    { key = Key.DownArrow, name = "DownArrow", direction = Vector3( 0, 0, 1 ) },
    { key = Key.LeftArrow, name = "LeftArrow", direction = Vector3( -1, 0, 0 ) },
    { key = Key.RightArrow, name = "RightArrow", direction = Vector3( 1, 0, 0 ) },
}

function Player1:Start()
    Debug.Log( string.format( "Hello from Player1: my actor is '%s'", self.Actor.Name ) )
end

function Player1:Update()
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

return Player1
