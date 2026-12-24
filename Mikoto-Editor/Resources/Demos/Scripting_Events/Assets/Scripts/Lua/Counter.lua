-- Station 7: counts up. Its fields are read and changed from C# by name ( LanguageBridge.cs ).
local Counter = {
    Properties = {
        Count = { Default = 0.0, Order = 1 },
        PerSecond = { Default = 1.0, Min = 0, Order = 2 },
    },
}

function Counter:Update()
    self.Count = self.Count + self.PerSecond * Time.DeltaTime
    self.Actor:GetComponent( "Text" ).Value = string.format( "%d", math.floor( self.Count ) )
end

return Counter
