-- Station 1: The default order ( ExecutionOrder = 0 ). Three behaviours share the actor, added in the
-- order Third, First, Second; ExecutionOrder decides who runs first ( see OrderFirst.cs ).
local OrderSecond = {
    ExecutionOrder = 0,
    DisallowMultiple = true,
    Properties = {
        ReadoutName = "Order readout / Lua",
    },
}

function OrderSecond:Awake()
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
end

function OrderSecond:Update()
    if self.readout then
        self.readout.Value = self.readout.Value .. "\n2 OrderSecond ( 0 )"
    end
end

return OrderSecond
