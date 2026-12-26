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

// A card for a far model: eight rows, each as wide as the model is there in any of the three pictures it
// mixes. It stands in front of the model, so that the pixel shader only ever moves depth away.

#include "base/ImpostorCard_Helpers.slang"

// The left and right edge of a row, -1 to 1.
float2 GetRowEdges( ImpostorRecord record, uint cells[kImpostorViews], float3 weights, uint row ) {
    float2 edges = float2( 1.0, -1.0 );

    for ( uint view = 0; view < kImpostorViews; ++view ) {
        if ( weights[view] <= 0.0 ) {
            continue;
        }

        uint picture = ( cells[view] & 0xFFFFu ) + ( cells[view] >> 16 ) * record.mGrid;
        uint2 rows = LoadBufferValue<uint2>( record.mRows, picture * sizeof( uint2 ) );
        uint bits = ( row < 4 ? rows.x : rows.y ) >> ( ( row % 4 ) * 8 );
        float left = float( bits & 15u ) / 8.0 - 1.0;
        float right = float( ( ( bits >> 4 ) & 15u ) + 1 ) / 8.0 - 1.0;
        edges = float2( min( edges.x, left ), max( edges.y, right ) );
    }

    return edges;
}

[shader( "vertex" )]
ImpostorVertex main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    static const uint2 corners[kImpostorRowVertices] = { uint2( 0, 0 ), uint2( 1, 0 ), uint2( 1, 1 ), uint2( 0, 0 ), uint2( 1, 1 ), uint2( 0, 1 ) };

    uint entry = LoadBufferValue<uint>( parameters.mEntries, kGeometryImpostorHeaderBytes + instanceID * sizeof( uint ) );
    uint slot = entry & kGeometryDrawSlotMask;
    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstanceRecord instance = LoadGeometryInstanceRecord( scene, slot );
    GeometryImpostorPlacement placement = LoadImpostorPlacement( scene, instance );
    ImpostorRecord record = LoadBufferValue<ImpostorRecord>( parameters.mRecords, placement.mImpostor * sizeof( ImpostorRecord ) );
    ImpostorFrame frame = GetImpostorFrame( scene, instance, slot, placement );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    bool isOrthographic = camera.mProjection[3][3] != 0.0;
    float3 eye = camera.mViewPosition.xyz;
    float3 toEye = isOrthographic ? camera.mViewMatrix[2].xyz : normalize( eye - frame.mCenter );
    ImpostorCamera card = MakeImpostorCamera( normalize( ToImpostorModel( frame, toEye ) ) );

    ImpostorView views[kImpostorViews];
    SelectImpostorViews( card.mToCamera, record.mGrid, record.mUpperHalfOnly != 0, views );

    ImpostorVertex output;
    uint cells[kImpostorViews];
    for ( uint view = 0; view < kImpostorViews; ++view ) {
        cells[view] = views[view].mCell.x | ( views[view].mCell.y << 16 );
        output.mWeights[view] = views[view].mWeight;
    }

    uint row = vertexID / kImpostorRowVertices;
    uint2 corner = corners[vertexID % kImpostorRowVertices];
    float2 edges = GetRowEdges( record, cells, output.mWeights, row );
    output.mPlace = float2( corner.x == 0 ? edges.x : edges.y, float( row + corner.y ) / float( kImpostorRows ) * 2.0 - 1.0 );
    output.mCells = uint3( cells[0], cells[1], cells[2] );
    output.mSlot = slot;
    output.mShown = float( ( entry >> kGeometryDrawLodShift ) + 1 ) / float( kGeometryImpostorFadeSteps );
    output.mToCamera = card.mToCamera;

    float3 world = frame.mCenter + ToImpostorWorld( frame, card.mRight * output.mPlace.x + card.mUp * output.mPlace.y ) * frame.mRadius;

    // Along the pixel's own ray, to in front of the sphere around the model.
    float distance = length( eye - frame.mCenter );
    world = isOrthographic ? world + toEye * frame.mRadius : lerp( world, eye, min( frame.mRadius / max( distance, kImpostorSmallest ), 0.99 ) );
    output.mPosition = CameraClipPosition( float4( world, 1.0 ), camera );
    return output;
}
