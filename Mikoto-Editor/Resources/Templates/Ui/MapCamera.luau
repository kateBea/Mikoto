-- The camera of a map: it looks straight down on whom it follows. What it sees is the picture of its Camera texture,
-- which the image "Map" of the canvas above it shows.
local MapCamera = {
    Properties = {
        Target = { Type = "Actor", Tooltip = "Whom the map follows, such as the hero. Without one it stays where it is." },
        Height = { Default = 50, Tooltip = "Meters above the target. Roofs above the camera are not on the map." },
        Meters = { Default = 40, Tooltip = "How much the map shows from one side to the other." },
        TurnsAlong = { Default = false, Tooltip = "Whether the map turns with the target. Without it, north is always up." },
    },
}

local DOWN = Vector3( 0, -1, 0 )
local NORTH = Vector3( 0, 0, -1 )

function MapCamera:Start()
    self.Camera = self.Actor:GetComponent( "Camera" )
end

function MapCamera:LateUpdate()
    self.Camera.OrthographicHeight = self.Meters

    if not self.Target then
        return
    end

    local target = self.Target.Transform
    self.Transform.Position = target.Position + Vector3( 0, self.Height, 0 )

    if self.TurnsAlong then
        local ahead = target.Forward
        local flat = Vector3( ahead.X, 0, ahead.Z )
        -- Somebody who looks straight up or down has no direction on a map.
        if flat.Magnitude > 0.01 then
            self.Transform.Rotation = Quaternion.LookRotation( DOWN, flat.Normalized )
        end
    else
        self.Transform.Rotation = Quaternion.LookRotation( DOWN, NORTH )
    end
end

return MapCamera
