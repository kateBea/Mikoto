-- Reacts to the widgets of this actor's Canvas. In the Canvas Inspector add a Button named
-- "Action", a Toggle named "Details", a Slider named "Volume" and a Text named "Status" ( a panel
-- may hold them as children ). Clicks and value changes wait for the script until it reads them.
local CanvasControls = {
    RequireComponent = { "Canvas" },
}

function CanvasControls:Start()
    self.canvas = self.Actor:GetComponent( "Canvas" )
end

function CanvasControls:Update()
    local canvas = self.canvas

    if canvas:WasClicked( "Action" ) then
        canvas:SetText( "Status", "Button activated" )
    end

    if canvas:WasValueChanged( "Details" ) then
        canvas:SetVisible( "Status", canvas:GetValue( "Details" ) > 0.5 )
    end

    if canvas:WasValueChanged( "Volume" ) then
        canvas:SetText( "Status", string.format( "Volume: %.0f%%", canvas:GetValue( "Volume" ) * 100 ) )
    end
end

return CanvasControls
