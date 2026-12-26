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

// Samples the wind field once per foliage instance at its root, so every vertex of every pass
// bends with the same wind without the CPU touching the instance:
//
//   root = M ( 0, rootHeight, 0, 1 ),   wind[ i ] = ( SampleWindField( root ), time )

#include "base/Geometry_Types.slang"
#include "base/Memory_Helpers.slang"
#include "base/Wind_Helpers.slang"

struct WindParameters {
    uint64_t mScene;
    uint64_t mField;    // GeometrySceneInfo::mWindFieldBuffer
    uint64_t mInstances;// instance slot per wind slot
    uint64_t mWind;     // float4 per wind slot, then the same of the last frame
    uint mCount;
    uint mHasPrevious;  // 0: what the buffer holds belongs to other instances
};
MKT_DECLARE_PUSH_CONSTANT( WindParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;

    if ( index >= parameters.mCount ) {
        return;
    }

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    uint slot = LoadBufferValue<uint>( parameters.mInstances, index * sizeof( uint ) );
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );
    GeometryMaterialDeform deform = LoadBufferValue<GeometryMaterialDeform>( scene.mMaterialDeforms, record.mMaterial * sizeof( GeometryMaterialDeform ) );

    float3 root = mul( LoadGeometryTransform( scene, slot ), float4( 0, deform.mFoliageShape.x, 0, 1 ) ).xyz;
    float time = WindFieldTime( parameters.mField );

    RWBufferReference<float4> wind = ( RWBufferReference<float4> )parameters.mWind;
    float4 current = float4( SampleWindField( parameters.mField, root ), time );
    float4 previous = wind[index];
    wind[parameters.mCount + index] = parameters.mHasPrevious != 0 ? previous : current;
    wind[index] = current;
}
