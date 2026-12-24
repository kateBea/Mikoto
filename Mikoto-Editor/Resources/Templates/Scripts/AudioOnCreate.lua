-- Plays an audio clip on this actor's AudioSource when Play starts. Add an AudioSource to the
-- actor, add this behaviour and pick Clip in the Inspector.
local AudioOnCreate = {
    RequireComponent = { "AudioSource" },
    Properties = {
        Clip = { Type = "Asset", Of = "AudioClip", Tooltip = "The clip to play; nothing plays while it is empty." },
    },
}

function AudioOnCreate:Start()
    local source = self.Actor:GetComponent( "AudioSource" )

    if self.Clip and self.Clip ~= "" and source then
        source:PlayClip( self.Clip )
    end
end

return AudioOnCreate
