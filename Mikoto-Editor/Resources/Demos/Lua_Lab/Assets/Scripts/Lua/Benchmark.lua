-- Station 4: a click times the same three loops: maths on numbers, calls into the engine, and
-- maths on Vector3. Nothing here is special to Luau, so an older build runs it too.
local Benchmark = {
    Properties = {
        Readout = { Type = "Component", Of = "Text", Order = 1 },
    },
}

local NUMBERS, CALLS, VECTORS = 3000000, 200000, 500000

local function numbers()
    local sum = 0.0

    for index = 1, NUMBERS do
        sum = sum + math.sqrt( index ) * 0.5 - index % 7
    end

    return sum
end

local function calls( transform )
    local sum = 0.0

    for _ = 1, CALLS do
        sum = sum + transform.Position.X
    end

    return sum
end

local function vectors()
    local position = Vector3( 0, 0, 0 )
    local velocity = Vector3( 1, 2, 3 )

    for _ = 1, VECTORS do
        velocity = velocity * 0.999 + Vector3( 0, -0.01, 0 )
        position = position + velocity * 0.016
    end

    return position
end

-- Milliseconds of the fastest of three runs.
local function time( work, argument )
    local best = math.huge

    for _ = 1, 3 do
        local started = os.clock()
        work( argument )
        best = math.min( best, ( os.clock() - started ) * 1000 )
    end

    return best
end

function Benchmark:OnMouseDown()
    local text = string.format( "3 M steps on numbers  %.1f ms\n200 k engine calls  %.1f ms\n500 k Vector3 steps  %.1f ms",
        time( numbers ), time( calls, self.Transform ), time( vectors ) )

    Debug.Log( text )

    if self.Readout then
        self.Readout.Value = text
    end
end

return Benchmark
