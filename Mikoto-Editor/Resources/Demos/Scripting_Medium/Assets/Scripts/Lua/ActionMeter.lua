-- Station 6: reads the project's input actions ( Project Settings > Input actions ) instead of
-- keys: Horizontal and Vertical move the puck on its pad, Jump flashes it. The same actions work
-- with the arrow keys, WASD or a gamepad.
local ActionMeter = {
    Properties = {
        Reach = { Default = 0.35, Tooltip = "Metres the puck goes from the pad's centre at full input." },
        ReadoutName = "Actions readout / Lua",
    },
}

local kJumpHeight = 0.25
local kJumpDecay = 4.0

function ActionMeter:Start()
    self.centre = self.Transform.LocalPosition
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.jump = 0
end

function ActionMeter:Update()
    local horizontal = Input.GetAxis( "Horizontal" )
    local vertical = Input.GetAxis( "Vertical" )

    if Input.GetActionDown( "Jump" ) then
        self.jump = 1
    end

    self.jump = math.max( 0, self.jump - kJumpDecay * Time.DeltaTime )
    self.Transform.LocalPosition = self.centre + Vector3( horizontal * self.Reach, self.jump * kJumpHeight, -vertical * self.Reach )

    if self.readout then
        self.readout.Value = string.format( "Lua\nHorizontal %+.2f\nVertical %+.2f\nJump %s", horizontal, vertical, Input.GetAction( "Jump" ) and "held" or "-" )
    end
end

return ActionMeter
