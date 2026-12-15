-- Station 2: a dynamic crate. V throws it up with an impulse ( Rigidbody:AddForce ); each landing
-- flashes it and shows how hard it hit ( OnCollisionEnter ).
local Bouncer = {
    RequireComponent = { "Rigidbody" },
    Properties = {
        Impulse = { Default = 6.0, Tooltip = "Newton-seconds upward." },
        ReadoutName = "Crate readout / Lua",
    },
}

-- How fast a flash fades, per second.
local kFlashDecay = 3.0

function Bouncer:Start()
    self.body = self.Actor:GetComponent( "Rigidbody" )
    self.renderer = self.Actor:GetComponent( "Renderer" )
    local readout = Actor.Find( self.ReadoutName )
    self.readout = readout and readout:GetComponent( "Text" )
    self.flash, self.landings = 0, 0
end

function Bouncer:Update()
    if Input.GetKeyDown( Key.V ) then
        -- A small spin with the throw shows AddTorque as well.
        self.body:AddForce( Vector3( 0, self.Impulse, 0 ), ForceMode.Impulse )
        self.body:AddTorque( Vector3( 0.3, 0, 0.5 ), ForceMode.Impulse )
    end

    self.flash = math.max( 0, self.flash - kFlashDecay * Time.DeltaTime )

    if self.renderer then
        self.renderer.EmissionColor = Color( self.flash, self.flash, self.flash, 1 )
    end
end

function Bouncer:OnCollisionEnter( collision )
    local speed = collision.RelativeVelocity.Magnitude
    self.flash = Mathf.Clamp01( speed / 5 )
    self.landings = self.landings + 1

    if self.readout then
        local other = collision.Actor
        self.readout.Value = string.format( "Lua crate: hit %s\nat %.1f m/s ( #%d )", other and other.Name or "?", speed, self.landings )
    end
end

return Bouncer
