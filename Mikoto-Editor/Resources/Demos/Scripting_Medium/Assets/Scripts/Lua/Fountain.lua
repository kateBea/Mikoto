-- Station 4: throws balls from a pool. It makes copies of its hidden template with
-- Actor.Instantiate until the pool is full, then reuses the oldest ( SetActive ) instead of
-- making more. X destroys the pool ( Actor.Destroy ) and it fills again.
local Fountain = {
    Properties = {
        PoolSize = { Default = 12, Type = "Int", Range = { 1, 32 } },
        Interval = { Default = 0.35, Tooltip = "Seconds between balls." },
        LaunchSpeed = { Default = 5.0, Tooltip = "Metres per second upward, with a little scatter." },
        ReadoutName = "Pool readout / Lua",
    },
}

local kScatter = 0.8
local kSpawnHeight = 0.6

function Fountain:Start()
    local template = self.Transform:Find( "Ball template" )
    self.template = template.Actor
    self.template:SetActive( false )
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.pool, self.next, self.made, self.untilNext = {}, 1, 0, 0
end

function Fountain:Update()
    if Input.GetKeyDown( Key.X ) then
        for _, ball in ipairs( self.pool ) do
            Actor.Destroy( ball )
        end

        self.pool, self.next = {}, 1
    end

    self.untilNext = self.untilNext - Time.DeltaTime

    if self.untilNext <= 0 then
        self.untilNext = self.Interval
        self:Throw()
    end

    if self.readout then
        self.readout.Value = string.format( "Lua pool: %d/%d\nmade %d in all", #self.pool, self.PoolSize, self.made )
    end
end

function Fountain:Throw()
    local position = self.Transform.Position + Vector3( 0, kSpawnHeight, 0 )
    local ball

    if #self.pool < self.PoolSize then
        ball = Actor.Instantiate( self.template, position, Quaternion.Identity )
        table.insert( self.pool, ball )
        self.made = self.made + 1
    else
        -- Reuse the oldest: no new actor.
        ball = self.pool[self.next]
        self.next = self.next % #self.pool + 1
        ball.Transform.Position = position
    end

    ball:SetActive( true )
    local body = ball:GetComponent( "Rigidbody" )

    if body then
        body.Velocity = Vector3( ( math.random() * 2 - 1 ) * kScatter, self.LaunchSpeed, ( math.random() * 2 - 1 ) * kScatter )
    end
end

return Fountain
