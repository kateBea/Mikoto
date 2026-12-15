-- A small rigid-body playground, not a character controller: WASD moves the box on the
-- ground plane, Space kicks it upward and R puts it back. Stopping Play restores the scene.
local StarterBoxController = {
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

function StarterBoxController:Start()
    self.body = self.Actor:GetComponent( "Rigidbody" )
    self.spawnPosition = self.Transform.LocalPosition
    self.spawnAngles = self.Transform.LocalEulerAngles
    Debug.Log( "Starter scene: WASD moves the blue box, Space kicks it upward, R resets it. Stop restores the scene." )
end

function StarterBoxController:Update()
    if Input.GetKeyDown( Key.R ) or self.Transform.LocalPosition.Y < kFallLimit then
        self.Transform.LocalEulerAngles = self.spawnAngles
        self.Transform.LocalPosition = self.spawnPosition
        self.body.Velocity = Vector3( 0, 0, 0 )
        self.body.AngularVelocity = Vector3( 0, 0, 0 )
        return
    end

    -- Diagonals are normalised, so two keys are not faster than one.
    local input = Vector3( axis( Key.A, Key.D ), 0, axis( Key.W, Key.S ) )

    if input.Magnitude > 0 then
        input = input.Normalized
    end

    -- Vertical velocity stays, so gravity and collisions still act; a kick happens once per press.
    local velocity = self.body.Velocity
    local blend = math.min( math.max( Time.DeltaTime, 0.0 ) * self.Acceleration, 1.0 )
    velocity.X = velocity.X + ( input.X * self.MoveSpeed - velocity.X ) * blend
    velocity.Z = velocity.Z + ( input.Z * self.MoveSpeed - velocity.Z ) * blend

    if Input.GetKeyDown( Key.Space ) then
        velocity.Y = self.KickSpeed
    end

    self.body.Velocity = velocity
end

return StarterBoxController
