-- Logs to the Console when Play starts: the first thing to try with a new script.
local HelloWorld = {
    Properties = {
        Greeting = { Default = "Hello from Lua!" },
    },
}

function HelloWorld:Start()
    Debug.Log( string.format( "%s ( from %s )", self.Greeting, self.Actor.Name ) )
end

return HelloWorld
