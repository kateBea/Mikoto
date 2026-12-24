-- The game ( Lua ): a gem that spins and bobs, and hides itself when the player walks into it
-- ( OnTriggerEnter ). GemGame ( C# ) counts the gems still active and shows them again on Enter.
local Gem = {
    Properties = {
        SpinSpeed = { Default = 120.0, Tooltip = "Degrees per second." },
        BobHeight = 0.15,
    },
}

local kPlayerPrefix = "Player"

function Gem:Start()
    self.home = self.Transform.LocalPosition
    -- Each gem bobs at its own phase, from where it stands.
    self.phase = self.home.X + self.home.Z
end

function Gem:Update()
    self.Transform:Rotate( Vector3( 0, self.SpinSpeed * Time.DeltaTime, 0 ) )
    self.Transform.LocalPosition = self.home + Vector3( 0, self.BobHeight * math.sin( Time.Elapsed * 3 + self.phase ), 0 )
end

function Gem:OnTriggerEnter( other )
    if string.sub( other.Actor.Name, 1, #kPlayerPrefix ) == kPlayerPrefix then
        self.Actor:SetActive( false )
    end
end

return Gem
