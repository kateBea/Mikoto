-- A small rigid-body playground, not a character controller: IJKL moves the cubes on the
-- ground plane, U kicks them upward and R puts them back. Stopping Play restores the scene.
local StarterCubesController = {
    RequireComponent = { "Rigidbody" },
    Properties = {
        MoveSpeed = { Default = 4.0, Tooltip = "Metres per second across the ground." },
        Acceleration = { Default = 18.0, Tooltip = "How quickly the velocity reaches the input, per second." },
        KickSpeed = { Default = 6.0, Tooltip = "Upward speed of a kick, in metres per second." },
    },
}

-- Below this height the body fell off the level and goes back.
local kFallLimit = -15.0

local function axis( negative, positive )
    return ( Input.GetKey( positive ) and 1.0 or 0.0 ) - ( Input.GetKey( negative ) and 1.0 or 0.0 )
end

function StarterCubesController:Start()
    self.body = self.Actor:GetComponent( "Rigidbody" )
    self.spawnPosition = self.Transform.LocalPosition
    self.spawnAngles = self.Transform.LocalEulerAngles
    Debug.Log( "Starter cubes: IJKL moves all four cubes, U tosses them, R resets them. WASD / Space controls the animated character." )
end

function StarterCubesController:Update()
    if Input.GetKeyDown( Key.R ) or self.Transform.LocalPosition.Y < kFallLimit then
        self.Transform.LocalEulerAngles = self.spawnAngles
        self.Transform.LocalPosition = self.spawnPosition
        self.body.Velocity = Vector3( 0, 0, 0 )
        self.body.AngularVelocity = Vector3( 0, 0, 0 )
        return
    end

    -- Diagonals are normalised, so two keys are not faster than one.
    local input = Vector3( axis( Key.J, Key.L ), 0, axis( Key.I, Key.K ) )

    if input.Magnitude > 0 then
        input = input.Normalized
    end

    -- Vertical velocity stays, so gravity and collisions still act; a kick happens once per press.
    local velocity = self.body.Velocity
    local blend = math.min( math.max( Time.DeltaTime, 0.0 ) * self.Acceleration, 1.0 )
    local x = velocity.X + ( input.X * self.MoveSpeed - velocity.X ) * blend
    local y = if Input.GetKeyDown( Key.U ) then self.KickSpeed else velocity.Y
    local z = velocity.Z + ( input.Z * self.MoveSpeed - velocity.Z ) * blend

    self.body.Velocity = Vector3( x, y, z )
end

return StarterCubesController
