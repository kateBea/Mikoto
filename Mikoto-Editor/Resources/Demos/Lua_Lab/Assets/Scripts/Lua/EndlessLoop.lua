-- Station 2: a click starts a loop that never ends. After the time limit the engine stops it with
-- an error that names the line, and the game goes on. ( scripting.lua_time_limit in the editor's
-- configuration; built games have no limit. )
local EndlessLoop = {
    Properties = {
        Readout = { Type = "Component", Of = "Text", Order = 1 },
    },
}

local function neverEnds()
    local turns = 0

    while true do
        turns = turns + 1
    end
end

function EndlessLoop:Awake()
    self.stopped = 0
end

function EndlessLoop:OnMouseDown()
    local started = os.clock()

    -- pcall catches the error here, to show it. Without it, the Console gets it.
    local _, message = pcall( neverEnds )
    self.stopped = self.stopped + 1

    if self.Readout then
        self.Readout.Value = string.format( "Stopped %d x, after %.1f s:\n%s", self.stopped, os.clock() - started, tostring( message ) )
    end
end

return EndlessLoop
