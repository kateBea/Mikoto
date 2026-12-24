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

// Places water stays out of ( scene::DryAreaComponent ): each is a convex shape of thirteen slabs in its
// actor's space, so a point or a ray is tested with a few dot products.

#pragma once
#include "Water_Helpers.slang"

static const uint kWaterDryDirectionCount = 13;
static const float3 kWaterDryDirections[kWaterDryDirectionCount] = {
    float3( 1, 0, 0 ), float3( 0, 1, 0 ), float3( 0, 0, 1 ),
    float3( 1, 1, 0 ), float3( 1, -1, 0 ), float3( 1, 0, 1 ), float3( 1, 0, -1 ), float3( 0, 1, 1 ), float3( 0, 1, -1 ),
    float3( 1, 1, 1 ), float3( 1, 1, -1 ), float3( 1, -1, 1 ), float3( 1, -1, -1 )
};

// Matches WaterDryAreaGPU in WaterSimulationModule.cc: two slabs per float4.
struct WaterDryArea {
    float4x4 mWorldToLocal;
    float4 mSlabs[7];
};

// How far a ray runs inside the area, starting inside it; zero when it starts outside.
float GetWaterDryExit( WaterDryArea area, float3 origin, float3 direction ) {
    float3 local = mul( area.mWorldToLocal, float4( origin, 1 ) ).xyz;
    float3 ray = mul( ( float3x3 )area.mWorldToLocal, direction );
    float exit = 1e9;

    for ( uint index = 0; index < kWaterDryDirectionCount; ++index ) {
        float2 slab = index % 2 == 0 ? area.mSlabs[index / 2].xy : area.mSlabs[index / 2].zw;
        float along = dot( local, kWaterDryDirections[index] );
        float speed = dot( ray, kWaterDryDirections[index] );

        if ( along < slab.x || along > slab.y ) {
            return 0;
        }

        if ( abs( speed ) > 1e-8 ) {
            exit = min( exit, ( ( speed > 0 ? slab.y : slab.x ) - along ) / speed );
        }
    }

    return exit;
}

// The same through every dry area of the scene, one after another where they touch.
float GetWaterDryExit( WaterSurface surface, float3 origin, float3 direction ) {
    BufferReference<WaterDryArea> areas = ( BufferReference<WaterDryArea> )surface.mDryAreas;
    float distance = 0;

    for ( uint index = 0; index < surface.mDryRange.x; ++index ) {
        distance += GetWaterDryExit( areas[index], origin + direction * distance, direction );
    }

    return distance;
}

bool IsWaterDry( WaterSurface surface, float3 position ) {
    return GetWaterDryExit( surface, position, float3( 0, 1, 0 ) ) > 0;
}
