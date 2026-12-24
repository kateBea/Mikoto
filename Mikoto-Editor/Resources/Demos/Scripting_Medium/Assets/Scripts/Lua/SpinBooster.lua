-- Station 1: a second behaviour on the Spinner's actor. While B is held it reaches its neighbour
-- through GetBehaviour and speeds it up, and lights the cube.
local SpinBooster = {
    RequireComponent = { "Spinner" },
    Properties = {
        BoostFactor = { Default = 4.0, Range = { 1, 10 } },
        BoostGlow = Color( 1.0, 0.6, 0.2, 1 ),
    },
}

function SpinBooster:Start()
    -- Behaviours of the same actor find each other by class ( Unity's GetComponent ).
    self.spinner = self.Actor:GetBehaviour( "Spinner" )
    self.renderer = self.Actor:GetComponent( "Renderer" )
    self.normalSpeed = self.spinner.DegreesPerSecond
end

function SpinBooster:Update()
    local boosting = Input.GetKey( Key.B )
    self.spinner.DegreesPerSecond = boosting and self.normalSpeed * self.BoostFactor or self.normalSpeed

    if self.renderer then
        self.renderer.EmissionColor = boosting and self.BoostGlow or Color.Black
    end
end

return SpinBooster
