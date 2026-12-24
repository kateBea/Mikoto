--!native
-- Station 3: a flock of birds, compiled to machine code. FlockInterpreted runs the same code.
local MODE = "Native code"

local Flock = {
    Properties = {
        Readout = { Type = "Component", Of = "Text", Order = 1 },
        Count = { Type = "Int", Default = 200, Min = 1, Tooltip = "Birds to simulate; the scene's cubes show the first ones", Order = 2 },
        Bounds = { Default = Vector3( 2.2, 1.0, 1.4 ), Order = 3 },
    },
}

local NEIGHBOR_RADIUS = 0.6
local SEPARATION_RADIUS = 0.22
local MIN_SPEED, MAX_SPEED = 0.6, 1.6

-- How strongly each rule steers.
local COHESION, ALIGNMENT, SEPARATION, RETURN = 1.2, 0.9, 3.0, 4.0

-- The time shown is an average, so that it can be read.
local SMOOTHING = 0.05

local function clampSpeed( velocity: Vector3 ): Vector3
    local speed = velocity.Magnitude
    return velocity / math.max( speed, 1e-4 ) * math.clamp( speed, MIN_SPEED, MAX_SPEED )
end

-- Numbers from -1 to 1, the same ones for the same seed.
local function newRandom( seed: number ): () -> number
    return function()
        seed = ( seed * 16807 ) % 2147483647
        return seed / 2147483647 * 2 - 1
    end
end

-- One step of the flock: every bird looks at every other one.
local function step( positions: { Vector3 }, velocities: { Vector3 }, bounds: Vector3, deltaTime: number )
    local count = #positions
    local near = NEIGHBOR_RADIUS * NEIGHBOR_RADIUS
    local close = SEPARATION_RADIUS * SEPARATION_RADIUS

    for index = 1, count do
        local position: Vector3 = positions[index]
        local center = Vector3( 0, 0, 0 )
        local heading = Vector3( 0, 0, 0 )
        local push = Vector3( 0, 0, 0 )
        local neighbors = 0

        for other = 1, count do
            local offset: Vector3 = positions[other] - position
            local x, y, z = offset.X, offset.Y, offset.Z
            local distance = x * x + y * y + z * z

            if other ~= index and distance < near then
                center += offset
                heading += velocities[other]
                neighbors += 1

                if distance < close then
                    push -= offset
                end
            end
        end

        local velocity: Vector3 = velocities[index]
        local steer = push * SEPARATION / SEPARATION_RADIUS

        if neighbors > 0 then
            steer += center / neighbors * COHESION + ( heading / neighbors - velocity ) * ALIGNMENT
        end

        -- Back into the box when outside.
        steer += Vector3(
            math.clamp( position.X, -bounds.X, bounds.X ) - position.X,
            math.clamp( position.Y, -bounds.Y, bounds.Y ) - position.Y,
            math.clamp( position.Z, -bounds.Z, bounds.Z ) - position.Z ) * RETURN

        velocities[index] = clampSpeed( velocity + steer * deltaTime )
    end

    for index = 1, count do
        positions[index] += velocities[index] * deltaTime
    end
end

function Flock:Start()
    self.positions, self.velocities, self.birds = {}, {}, {}
    self.milliseconds = 0

    -- The same start in both flocks.
    local random = newRandom( 7 )

    for index = 1, self.Count do
        self.positions[index] = Vector3( random() * self.Bounds.X, random() * self.Bounds.Y, random() * self.Bounds.Z )
        self.velocities[index] = clampSpeed( Vector3( random(), random(), random() ) )
    end

    for index = 0, self.Transform.ChildCount - 1 do
        self.birds[index + 1] = self.Transform:GetChild( index )
    end
end

function Flock:Update()
    local started = os.clock()
    step( self.positions, self.velocities, self.Bounds, math.min( Time.DeltaTime, 1 / 30 ) )
    local elapsed = ( os.clock() - started ) * 1000
    self.milliseconds += ( elapsed - self.milliseconds ) * SMOOTHING

    for index, bird in ipairs( self.birds ) do
        bird.LocalPosition = self.positions[index]
        bird.LocalRotation = Quaternion.LookRotation( self.velocities[index] )
    end

    if self.Readout then
        self.Readout.Value = string.format( "%s\n%d birds: %.2f ms", MODE, self.Count, self.milliseconds )
    end
end

return Flock
