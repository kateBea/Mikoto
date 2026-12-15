-- Station 2: the head turns to face the target ( Transform:LookAt ), and its child moon turns
-- with it. The readout shows the moon in its parent's space ( LocalPosition ) and in the world
-- ( Position ), and TransformPoint turning one into the other.
local Watcher = {
    Properties = {
        Target = { Type = "Actor", Tooltip = "What the head looks at: drag the player here." },
        ReadoutName = "Watcher readout / Lua",
    },
}

function Watcher:Start()
    self.moon = self.Transform:Find( "Moon" )
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
end

local function format( v )
    return string.format( "%.1f %.1f %.1f", v.X, v.Y, v.Z )
end

function Watcher:LateUpdate()
    if self.Target then
        self.Transform:LookAt( self.Target.Transform.Position )
    end

    if not self.moon or not self.readout then
        return
    end

    local localPosition = self.moon.LocalPosition
    self.readout.Value = "Lua moon\nlocal  " .. format( localPosition ) .. "\nworld  " .. format( self.moon.Position )
        .. "\nTransformPoint " .. format( self.Transform:TransformPoint( localPosition ) )
end

return Watcher
