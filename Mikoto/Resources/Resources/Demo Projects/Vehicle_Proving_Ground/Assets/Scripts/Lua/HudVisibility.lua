local HudVisibility = {}
HudVisibility.Properties = {}

function HudVisibility:OnCreate()
    self.mCanvas = Entity:GetCanvas()
    self.mRoots = {}
    self.mVisible = true
    self.mToggleWasDown = false
    -- Root visibility also hides child widgets from rendering and hit testing.
    -- Keep this script alive so H can restore the HUD while driving continues.
    for _, name in ipairs({ "Speedometer", "Drive settings", "Readable driving footer", "Readable pedal panel" }) do
        local id = self.mCanvas:FindElement(name)
        table.insert(self.mRoots, id)
        self.mCanvas:SetElementVisible(id, true)
    end
end

function HudVisibility:OnUpdate(dt)
    -- Input is focus-gated by the engine binding. Hold H without retriggering.
    local isToggleDown = Input.IsKeyPressed(KeyCode.H)
    if isToggleDown and not self.mToggleWasDown then
        self.mVisible = not self.mVisible
        for _, id in ipairs(self.mRoots) do
            self.mCanvas:SetElementVisible(id, self.mVisible)
        end
    end
    self.mToggleWasDown = isToggleDown
end

return HudVisibility
