-- Station 1: writes each lifecycle message on its Text as it runs ( Unity's order: Awake,
-- OnEnable, Start, then FixedUpdate, Update and LateUpdate every frame ). Z disables the
-- behaviour for two seconds, so OnDisable and OnEnable show too.
local LifecycleLog = {
    RequireComponent = { "Text" },
}

local kDisabledSeconds = 2.0

function LifecycleLog:Awake()
    self.text = self.Actor:GetComponent( "Text" )
    self.events = {}
    self.updates, self.fixedUpdates, self.lateUpdates = 0, 0, 0
    self:Add( "Awake" )
end

function LifecycleLog:OnEnable()
    self:Add( "OnEnable" )
end

function LifecycleLog:Start()
    self:Add( "Start" )
end

function LifecycleLog:FixedUpdate()
    self.fixedUpdates = self.fixedUpdates + 1
end

function LifecycleLog:Update()
    self.updates = self.updates + 1

    -- A coroutine keeps running while its behaviour is disabled, so it can enable it again.
    if Input.GetKeyDown( Key.Z ) then
        self:StartCoroutine( function( behaviour )
            behaviour.Enabled = false
            coroutine.yield( WaitForSeconds( kDisabledSeconds ) )
            behaviour.Enabled = true
        end )
    end
end

function LifecycleLog:LateUpdate()
    self.lateUpdates = self.lateUpdates + 1
    self:Show()
end

function LifecycleLog:OnDisable()
    self:Add( "OnDisable" )
    self:Show()
end

function LifecycleLog:Add( message )
    table.insert( self.events, string.format( "%s  ( frame %d )", message, Time.FrameCount ) )
end

function LifecycleLog:Show()
    self.text.Value = "Lua\n" .. table.concat( self.events, "\n" ) ..
        string.format( "\nFixedUpdate x%d\nUpdate x%d\nLateUpdate x%d", self.fixedUpdates, self.updates, self.lateUpdates )
end

return LifecycleLog
