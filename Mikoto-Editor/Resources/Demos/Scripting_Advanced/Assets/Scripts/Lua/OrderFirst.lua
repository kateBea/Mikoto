-- Station 1: Starts the line ( ExecutionOrder = -100 ). Three behaviours share the actor, added in the
-- order Third, First, Second; ExecutionOrder decides who runs first ( see OrderFirst.cs ).
local OrderFirst = {
    ExecutionOrder = -100,
    DisallowMultiple = true,
    Properties = {
        ReadoutName = "Order readout / Lua",
    },
}

function OrderFirst:Awake()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
end

function OrderFirst:Update()
    if self.readout then
        self.readout.Value = string.format( "Lua frame %03d\n1 OrderFirst ( -100 )", Time.FrameCount % 1000 )
    end
end

return OrderFirst
