-- Logs what the Lua math types do: arithmetic, fields, Dot and Cross, Normalized and Lerp,
-- equality. Space toggles moving the actor with the arrow keys.
local VectorMath = {
    Properties = {
        Speed = { Default = 20.0, Tooltip = "Metres per second while moving." },
    },
}

function VectorMath:Start()
    Debug.Log( "=== Vector math ===" )

    local a = Vector3( 1, 2, 3 )
    local b = Vector3( 4, 5, 6 )
    Debug.Log( "a + b = " .. tostring( a + b ) .. ", ( a + b ) * 0.5 = " .. tostring( ( a + b ) * 0.5 ) .. ", -a = " .. tostring( -a ) )
    Debug.Log( string.format( "a.X, a.Y, a.Z = %.1f, %.1f, %.1f", a.X, a.Y, a.Z ) )
    Debug.Log( "Dot( a, b ) = " .. Vector3.Dot( a, b ) .. ", Cross( a, b ) = " .. tostring( Vector3.Cross( a, b ) ) )
    Debug.Log( "a.Magnitude = " .. a.Magnitude .. ", a.Normalized = " .. tostring( a.Normalized ) )
    Debug.Log( "Lerp( a, b, 0.25 ) = " .. tostring( Vector3.Lerp( a, b, 0.25 ) ) )
    Debug.Log( "a == Vector3( 1, 2, 3 ): " .. tostring( a == Vector3( 1, 2, 3 ) ) )

    local v2 = Vector2( 1, 2 ) + Vector2( 3, 4 )
    local v4 = ( Vector4( 1, 2, 3, 4 ) + Vector4( 5, 6, 7, 8 ) ) / 2
    Debug.Log( "Vector2 sum = " .. tostring( v2 ) .. ", Vector4 mean = " .. tostring( v4 ) )
    Debug.Log( "Mathf.Lerp( 0, 10, 0.3 ) = " .. Mathf.Lerp( 0, 10, 0.3 ) )

    self.moving = false
end

function VectorMath:Update()
    if Input.GetKeyDown( Key.Space ) then
        self.moving = not self.moving
        Debug.Log( self.moving and "Arrow keys move the actor" or "Moving off" )
    end

    if not self.moving then
        return
    end

    local x = ( Input.GetKey( Key.RightArrow ) and 1 or 0 ) - ( Input.GetKey( Key.LeftArrow ) and 1 or 0 )
    local z = ( Input.GetKey( Key.DownArrow ) and 1 or 0 ) - ( Input.GetKey( Key.UpArrow ) and 1 or 0 )
    self.Transform.LocalPosition = self.Transform.LocalPosition + Vector3( x, 0, z ) * ( self.Speed * Time.DeltaTime )
end

return VectorMath
