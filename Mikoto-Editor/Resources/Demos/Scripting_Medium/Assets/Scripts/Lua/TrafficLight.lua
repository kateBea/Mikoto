-- Station 3: a coroutine runs the lights in order, waiting between them ( WaitForSeconds ), and
-- holds while P is down ( WaitWhile ). No timers in Update.
local TrafficLight = {
    Properties = {
        GreenSeconds = 2.0,
        AmberSeconds = 1.0,
        RedSeconds = 2.0,
    },
}

local kOff = Color( 0.02, 0.02, 0.02, 1 )

local function child( transform, name, component )
    local found = transform:Find( name )
    return found and found.Actor:GetComponent( component )
end

function TrafficLight:Start()
    self.red = child( self.Transform, "Red", "Renderer" )
    self.amber = child( self.Transform, "Amber", "Renderer" )
    self.green = child( self.Transform, "Green", "Renderer" )
    self.label = child( self.Transform, "Label", "Text" )
    self:StartCoroutine( self.Cycle )
end

function TrafficLight:Cycle()
    local cycle = 1

    while true do
        self:Light( self.green, "green", cycle, Color( 0.3, 3.0, 0.6, 1 ) )
        coroutine.yield( WaitForSeconds( self.GreenSeconds ) )

        self:Light( self.amber, "amber", cycle, Color( 3.0, 1.8, 0.15, 1 ) )
        coroutine.yield( WaitForSeconds( self.AmberSeconds ) )

        self:Light( self.red, "red", cycle, Color( 3.0, 0.3, 0.15, 1 ) )
        coroutine.yield( WaitForSeconds( self.RedSeconds ) )

        -- Holding P keeps the light red until it is let go.
        coroutine.yield( WaitWhile( function() return Input.GetKey( Key.P ) end ) )
        cycle = cycle + 1
    end
end

function TrafficLight:Light( lamp, name, cycle, color )
    for _, each in ipairs( { self.red, self.amber, self.green } ) do
        each.EmissionColor = each == lamp and color or kOff
    end

    if self.label then
        self.label.Value = string.format( "Lua\ncycle %d: %s", cycle, name )
    end
end

return TrafficLight
