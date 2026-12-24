-- Station 1: Ends the line ( ExecutionOrder = 100 ). Three behaviours share the actor, added in the
-- order Third, First, Second; ExecutionOrder decides who runs first ( see OrderFirst.cs ).
local OrderThird = {
    ExecutionOrder = 100,
    DisallowMultiple = true,
    Properties = {
        ReadoutName = "Order readout / Lua",
    },
}

function OrderThird:Awake()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
end

function OrderThird:Update()
    if self.readout then
        self.readout.Value = self.readout.Value .. "\n3 OrderThird ( 100 )"
    end
end

return OrderThird
