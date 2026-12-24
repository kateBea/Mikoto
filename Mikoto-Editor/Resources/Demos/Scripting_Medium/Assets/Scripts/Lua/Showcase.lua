-- Station 5: the engine components from a script. The lamp flickers ( Light ); K makes the dancer
-- change dance ( Animator:CrossFade ), puffs the particles ( ParticleSystem:Restart ), plays the
-- chime ( AudioSource:PlayClip ) and counts on the HUD ( Canvas:SetText ).
local Showcase = {
    Properties = {
        LampName = { Default = "Lamp / Lua", Header = "Scene", Order = 1 },
        DancerName = { Default = "Dancer / Lua", Order = 2 },
        EmitterName = { Default = "Puff / Lua", Order = 3 },
        HudName = { Default = "Station HUD", Order = 4 },
        HudElement = { Default = "Lua count", Order = 5 },
        Chime = { Type = "Asset", Of = "AudioClip", Order = 6 },
    },
}

local kPlayKey = Key.K

-- The dances the key steps through, as the dancer's model names its clips.
local kDances = { "Idle", "Walking", "Running", "Jump" }

local function component( name, kind )
    local actor = Actor.Find( name )
    return actor and actor:GetComponent( kind )
end

function Showcase:Start()
    self.lamp = component( self.LampName, "Light" )
    self.dancer = component( self.DancerName, "Animator" )
    self.puff = component( self.EmitterName, "ParticleSystem" )
    self.audio = self.Actor:GetComponent( "AudioSource" )
    self.hud = component( self.HudName, "Canvas" )
    self.baseIntensity = self.lamp and self.lamp.Intensity or 0
    self.presses = 0
end

function Showcase:Update()
    -- Two sines at unrelated rates make an uneven flicker.
    local time = Time.Elapsed

    if self.lamp then
        self.lamp.Intensity = self.baseIntensity * ( 0.8 + 0.12 * math.sin( time * 7.3 ) + 0.08 * math.sin( time * 17.9 ) )
    end

    if not Input.GetKeyDown( kPlayKey ) then
        return
    end

    self.presses = self.presses + 1

    if self.dancer then
        self.dancer:CrossFade( kDances[self.presses % #kDances + 1], 0.3 )
    end

    if self.puff then
        self.puff:Restart()
    end

    if self.audio and self.Chime and self.Chime ~= "" then
        self.audio:PlayClip( self.Chime )
    end

    if self.hud then
        self.hud:SetText( self.HudElement, "Lua: " .. self.presses )
    end
end

return Showcase
