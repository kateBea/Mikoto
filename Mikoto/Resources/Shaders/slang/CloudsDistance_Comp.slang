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

// Exact distances for empty-space skipping. Three passes run a separable Euclidean distance
// transform along x, y and z ( Felzenszwalb and Huttenlocher, "Distance Transforms of Sampled
// Functions", Theory of Computing 2012 ): each line takes the lower envelope of the parabolas
// ( x - q )^2 + f( q ). Two channels hold the squared distance to occupied and to empty voxels,
// which together give a signed distance. A fourth pass writes the signed distance into the field
// and packs a conservative byte per voxel for the march.
// https://cs.brown.edu/people/pfelzens/papers/dt-final.pdf

#include "base/Clouds_Density.slang"

struct CloudDistanceParameters {
    uint64_t mFrame;
    uint64_t mInput;
    uint64_t mOutput;
    uint mVolume;
    uint mAxis;
    uint mModelOutput;
};

MKT_DECLARE_PUSH_CONSTANT( CloudDistanceParameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) cloudModelOutputs;

static const float kCloudFarSquared = 1e20;// No feature on this line.

// Outside the cloud the stored distance is capped: farther skips gain nothing in a byte code.
static const float kCloudMaxOutsideDistance = 4.0;

// The packed bound subtracts two voxel diagonals, for trilinear reads and the voxel the march
// samples from.
static const float kCloudPackGuardDiagonals = 2.0;
static const float kCloudPackRounding = 1e-6;
static const float kCloudMinimumProfileDepth = 0.001;

groupshared float2 gSource[kCloudDistanceLineCapacity];
groupshared float2 gResult[kCloudDistanceLineCapacity];
groupshared int gSites[kCloudDistanceLineCapacity];
groupshared float gBoundaries[kCloudDistanceLineCapacity + 1];
groupshared uint gSiteCount;

// Pack pass: signed distance into the field, four byte codes per uint into the skip buffer.
void PackDistances( CloudsFrameData frame, CloudRecord cloud, uint3 dispatch ) {
    uint3 size = frame.mFieldSize;
    uint count = size.x * size.y * size.z;
    uint index = dispatch.x + dispatch.y * kCloudDistancePackDispatchWidth;

    if ( index >= ( count + kCloudDistancePackedVoxels - 1 ) / kCloudDistancePackedVoxels ) {
        return;
    }

    float3 metricExtent = CloudMetricExtent( cloud );
    float3 voxelSize = metricExtent / float3( size );
    float guard = kCloudPackGuardDiagonals * length( voxelSize );
    float halfVoxel = 0.5 * min( voxelSize.x, min( voxelSize.y, voxelSize.z ) );
    bool scalarGrid = !HasCloudFlag( cloud, kCloudAuthoredVoxels ) && cloud.mModel == kCloudModelGrid;
    uint packed = 0;

    for ( uint lane = 0; lane < kCloudDistancePackedVoxels; ++lane ) {
        uint offset = index * kCloudDistancePackedVoxels + lane;

        if ( offset >= count ) {
            continue;
        }

        uint3 voxel = uint3( offset % size.x, ( offset / size.x ) % size.y, offset / ( size.x * size.y ) );
        float2 squared = LoadBufferValue<float2>( parameters.mInput, offset * sizeof( float2 ) );
        float4 field = cloudModelOutputs[parameters.mModelOutput][voxel];

        // Distances are measured to voxel centres: half a voxel brings them to the voxel's surface.
        // Inside, the distance is also bounded by the box faces.
        float3 uv = ( float3( voxel ) + 0.5 ) / float3( size );
        float3 faces = min( uv, 1 - uv ) * metricExtent;
        float inside = min( max( sqrt( squared.y ) - halfVoxel, 0 ), min( faces.x, min( faces.y, faces.z ) ) );
        bool occupied = field.w > 0;

        field.x = occupied ? -inside : min( max( sqrt( squared.x ) - halfVoxel, 0 ), kCloudMaxOutsideDistance );

        // A scalar grid has no profile of its own: it ramps up over the profile depth inside.
        if ( scalarGrid ) {
            field.w = occupied ? saturate( inside / max( cloud.mProfileDepth, kCloudMinimumProfileDepth ) ) : 0;
        }

        cloudModelOutputs[parameters.mModelOutput][voxel] = field;

        // Rounded down, the byte stays a lower bound of the distance to cloud.
        uint code = uint( floor( saturate( sqrt( squared.x ) - guard - kCloudPackRounding ) * float( kCloudDistanceMaxCode ) ) );
        packed |= code << ( lane * kCloudDistanceBitsPerVoxel );
    }

    StoreBufferValue<uint>( parameters.mOutput, cloud.mDistanceOffset + index * sizeof( uint ), packed );
}

[shader( "compute" )]
[numthreads( kCloudDistanceLineCapacity, 1, 1 )]
void main( uint3 dispatch : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    CloudsFrameData frame = LoadCloudsFrame( parameters.mFrame );
    CloudRecord cloud = LoadCloud( frame, parameters.mVolume );

    if ( parameters.mAxis == kCloudDistancePackAxis ) {
        PackDistances( frame, cloud, dispatch );
        return;
    }

    uint3 size = frame.mFieldSize;
    uint count = size.x * size.y * size.z;
    uint axis = parameters.mAxis;
    uint line = group.x + group.y * kCloudDistanceLineDispatchWidth;

    if ( line >= count / size[axis] ) {
        return;
    }

    uint lane = thread.x;
    uint3 voxel = axis == 0 ? uint3( lane, line % size.y, line / size.y )
                : axis == 1 ? uint3( line % size.x, lane, line / size.x )
                            : uint3( line % size.x, line / size.x, lane );
    uint index = voxel.x + size.x * ( voxel.y + size.y * voxel.z );

    // The first axis seeds the channels from the field: 0 at occupied voxels for the first, at
    // empty voxels for the second.
    float2 source = kCloudFarSquared;

    if ( lane < size[axis] ) {
        if ( axis == 0 ) {
            float4 field = cloudVolumes[NonUniformResourceIndex( cloud.mFieldTexture )].Load( int4( voxel, 0 ) );
            source = field.w > 0 ? float2( 0, kCloudFarSquared ) : float2( kCloudFarSquared, 0 );
        }
        else {
            source = LoadBufferValue<float2>( parameters.mInput, index * sizeof( float2 ) );
        }
    }

    // Every lane reaches the barriers, even those past this line's length.
    gSource[lane] = source;
    gResult[lane] = kCloudFarSquared;
    GroupMemoryBarrierWithGroupSync();

    float3 voxelSize = CloudMetricExtent( cloud ) / float3( size );
    float spacing = voxelSize[axis];
    float squaredSpacing = spacing * spacing;

    for ( uint channel = 0; channel < kCloudDistanceChannelCount; ++channel ) {
        // Lane 0 builds the lower envelope: the parabola sites and where each takes over.
        // Parabolas from sites q and r cross at s = ( f( q ) - f( r ) + h^2 ( q^2 - r^2 ) ) / ( 2 h^2 ( q - r ) ).
        if ( lane == 0 ) {
            int last = -1;

            for ( uint sample = 0; sample < size[axis]; ++sample ) {
                float value = gSource[sample][channel];

                if ( value >= kCloudFarSquared ) {
                    continue;
                }

                float crossing = -kCloudFarSquared;

                while ( last >= 0 ) {
                    int previous = gSites[last];
                    crossing = ( value - gSource[previous][channel] + squaredSpacing * ( float( sample ) * sample - float( previous ) * previous ) ) /
                               ( 2 * squaredSpacing * ( float( sample ) - previous ) );

                    if ( crossing > gBoundaries[last] ) {
                        break;
                    }

                    --last;
                }

                gSites[++last] = int( sample );
                gBoundaries[last] = last == 0 ? -kCloudFarSquared : crossing;
                gBoundaries[last + 1] = kCloudFarSquared;
            }

            gSiteCount = uint( last + 1 );
        }

        GroupMemoryBarrierWithGroupSync();

        // Each lane finds the envelope interval it lies in, then evaluates that parabola.
        if ( lane < size[axis] && gSiteCount > 0 ) {
            uint low = 0;
            uint high = gSiteCount - 1;

            while ( low < high ) {
                uint middle = ( low + high ) / 2;

                if ( gBoundaries[middle + 1] < float( lane ) ) {
                    low = middle + 1;
                }
                else {
                    high = middle;
                }
            }

            int nearest = gSites[low];
            float delta = float( lane ) - nearest;
            gResult[lane][channel] = gSource[nearest][channel] + delta * delta * squaredSpacing;
        }

        GroupMemoryBarrierWithGroupSync();
    }

    if ( lane < size[axis] ) {
        StoreBufferValue<float2>( parameters.mOutput, index * sizeof( float2 ), gResult[lane] );
    }
}
