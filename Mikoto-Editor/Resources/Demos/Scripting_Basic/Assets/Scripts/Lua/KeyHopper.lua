-- Station 3: hops while its key is held and shows what Input reads: the key, the mouse position
-- and the left mouse button.
local KeyHopper = {
    Properties = {
        ReadoutName = { Default = "Input readout / Lua", Tooltip = "The Text actor that shows the input." },
        HopSpeed = { Default = 3.0, Tooltip = "Metres per second of the hop." },
    },
}

local kGravity = 9.81
local kHopKey = Key.K

function KeyHopper:Start()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.ground = self.Transform.LocalPosition
    self.height, self.velocity = 0, 0
end

function KeyHopper:Update()
    local dt = Time.DeltaTime
    local held = Input.GetKey( kHopKey )

    -- A hop starts on the ground while the key is held, then falls under gravity.
    if held and self.height <= 0 then
        self.velocity = self.HopSpeed
    end

    self.velocity = self.velocity - kGravity * dt
    self.height = math.max( 0, self.height + self.velocity * dt )
    self.Transform.LocalPosition = self.ground + Vector3( 0, self.height, 0 )

    if self.readout then
        local mouse = Input.MousePosition
        self.readout.Value = string.format( "Lua: hold K\nK held: %s\nmouse: %.0f, %.0f\nleft button: %s",
            held and "yes" or "no", mouse.X, mouse.Y, Input.GetMouseButton( MouseButton.Left ) and "down" or "up" )
    end
end

return KeyHopper
