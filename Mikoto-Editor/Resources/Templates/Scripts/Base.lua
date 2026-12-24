-- The smallest Lua behaviour: the table this file returns is the class ( Unity's MonoBehaviour ).
-- Declare the messages you need; Properties are the fields the Inspector shows.
local Base = {
    Properties = {},
}

-- Once, when the behaviour is created ( before any Start ).
function Base:Awake()
end

-- Once, before the first Update.
function Base:Start()
end

-- Every frame; Time.DeltaTime is the frame's step.
function Base:Update()
end

-- Once, when the behaviour or its actor goes, or Play ends.
function Base:OnDestroy()
end

return Base
