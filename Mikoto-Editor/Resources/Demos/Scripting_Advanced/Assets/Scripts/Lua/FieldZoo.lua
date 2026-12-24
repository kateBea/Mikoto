-- Station 5: one field of every kind the Inspector draws, as Properties descriptors. Select the
-- cube during Play and change them: the readout follows.
local FieldZoo = {
    Properties = {
        Toggle = { Default = true, Header = "Values", Order = 1 },
        Count = { Default = 3, Type = "Int", Range = { 0, 10 }, Order = 2 },
        Speed = { Default = 1.5, Min = 0, Order = 3 },
        Note = { Default = "Fields in Lua:\nthe Properties table", Lines = 2, Order = 4 },
        Size = { Default = Vector2( 1, 2 ), Order = 5 },
        Offset = { Default = Vector3( 0, 0.5, 0 ), Order = 6 },
        Tint = { Default = Color( 0.2, 0.45, 0.95, 1 ), Order = 7 },
        Mood = { Type = "Enum", Values = { "Calm", "Curious", "Bold" }, Default = "Curious", Order = 8 },
        Friend = { Type = "Actor", Header = "References", Tooltip = "Any actor in the scene.", Order = 9 },
        Lamp = { Type = "Component", Of = "Light", Tooltip = "A component of an actor.", Order = 10 },
        Watcher = { Type = "Component", Of = "Watcher", Tooltip = "A behaviour of an actor.", Order = 11 },
        Icon = { Type = "Asset", Of = "Texture", Tooltip = "A file of the project.", Order = 12 },
        Steps = { Type = "Float", List = true, Default = { 0.5, 1, 2 }, Header = "Lists", Order = 13 },
        Names = { Type = "String", List = true, Default = { "Ada", "Grace" }, Order = 14 },
        Hidden = { Default = 42, Type = "Int", Hidden = true, Order = 15 },
        ReadoutName = { Default = "Fields readout / Lua", Order = 16 },
    },
}

function FieldZoo:Start()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.renderer = self.Actor:GetComponent( "Renderer" )
end

local function name( object )
    return object and object.Actor and object.Actor.Name or ( object and object.Name ) or "none"
end

function FieldZoo:Update()
    if self.renderer then
        self.renderer.Color = self.Tint
    end

    if not self.readout then
        return
    end

    self.readout.Value = string.format( "Lua  %s  count %d  speed %.1f\nmood %s  steps %s\nfriend %s  lamp %s\nwatcher %s  icon %s",
        self.Toggle and "on" or "off", self.Count, self.Speed, self.Mood, table.concat( self.Steps, ", " ),
        name( self.Friend ), name( self.Lamp ), name( self.Watcher ), self.Icon ~= "" and self.Icon or "none" )
end

return FieldZoo
