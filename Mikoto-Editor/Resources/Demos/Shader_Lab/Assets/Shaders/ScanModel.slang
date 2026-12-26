//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// The scanned points as a small glowing model on a table. Each is a square that faces the camera.

#include "Mikoto.slang"

struct Model {
    Buffer<float4> points;
    float3 origin;// the scanner's place
    float3 table;
    [Range( 0.005, 0.1 )] float scale = 0.035;
    [Range( 0.001, 0.02 )] float size = 0.0035;
    [Range( 1, 60 )] float seconds = 14;
    [Color] float3 low = float3( 0.05, 0.35, 1 );
    [Color] float3 high = float3( 1, 0.55, 0.15 );
};
MKT_SHADER_PARAMETERS( Model, model );

struct Corner {
    float4 position : SV_Position;
    float3 color : COLOR;
};

[shader( "vertex" )]
Corner PlaceCorner( uint vertex : SV_VertexID, uint instance : SV_InstanceID ) {
    static const float2 kPlaces[6] = { float2( -1, -1 ), float2( 1, -1 ), float2( -1, 1 ), float2( 1, -1 ), float2( 1, 1 ), float2( -1, 1 ) };
    const float4 point = model.points[instance];
    const float age = GetTime() - point.w;

    Corner result;
    result.color = float3( 0 );

    // Outside of the picture.
    result.position = float4( 2, 2, 2, 1 );

    if ( point.w <= 0 || age > model.seconds ) {
        return result;
    }

    const float3 place = model.table + ( point.xyz - model.origin ) * model.scale;
    const float2 corner = kPlaces[vertex] * model.size;
    const float fresh = saturate( 1 - age * 1.5 );
    const float fading = saturate( ( model.seconds - age ) * 0.5 );

    result.position = ToScreen( place + GetCameraRight() * corner.x + GetCameraUp() * corner.y );
    result.color = ( lerp( model.low, model.high, saturate( ( point.y - 0.1 ) / 6 ) ) * 0.9 + fresh * 2 ) * fading;
    return result;
}

[shader( "pixel" )]
float4 Shade( Corner corner ) : SV_Target {
    return float4( corner.color, 1 );
}
