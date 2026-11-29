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

#include "base/GeometryDraw_Helpers.slang"

static const uint kCullFrustumPlaneCount = 6;

struct DrawBounds {
    float4 mCenter;
    float4 mExtent;
};

struct CullParameters {
    float4 mPlanes[kCullFrustumPlaneCount];
    BufferReference<DrawIndexedIndirectCommand> mSource;
    BufferReference<DrawBounds> mBounds;
    RWBufferReference<DrawIndexedIndirectCommand> mOutput;
    uint mCount;
    uint mOptions;
};
MKT_DECLARE_PUSH_CONSTANT( CullParameters, parameters );

groupshared uint mVisibleCount;
groupshared uint mOpaqueCount;

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint local : SV_GroupIndex, uint3 group : SV_GroupID ) {
    uint index = thread.x;
    bool countsEnabled = ( parameters.mOptions & kGeometryIndirectCountBit ) != 0;

    if ( countsEnabled && local == 0 ) {
        mVisibleCount = 0;
        mOpaqueCount = 0;
    }

    if ( countsEnabled ) {
        GroupMemoryBarrierWithGroupSync();
    }

    // Tail lanes must reach group barriers too. Only valid lanes fetch source
    // records; the fixed-count fallback still writes invisible draws as zero.
    if ( index < parameters.mCount ) {
        DrawIndexedIndirectCommand command = parameters.mSource[index];

        if ( ( parameters.mOptions & kGeometryCullEnabledBit ) != 0 ) {
            DrawBounds bounds = parameters.mBounds[index];

            // Animated/conservative bounds remain visible. Reject only a box
            // wholly outside one plane, using the same tolerance as CPU shadows.
            if ( bounds.mExtent.w > 0 ) {
                for ( uint planeIndex = 0; planeIndex < kCullFrustumPlaneCount; ++planeIndex ) {
                    float4 plane = parameters.mPlanes[planeIndex];
                    float distance = dot( plane.xyz, bounds.mCenter.xyz ) + plane.w;
                    float radius = dot( abs( plane.xyz ), bounds.mExtent.xyz );
                    float tolerance = 1e-5 * ( dot( abs( plane.xyz ), abs( bounds.mCenter.xyz ) ) + abs( plane.w ) + radius + 1 );

                    if ( distance + radius < -tolerance ) {
                        command.mInstanceCount = 0;
                        break;
                    }
                }
            }
        }

        parameters.mOutput[index] = command;

        if ( countsEnabled && command.mInstanceCount != 0 ) {
            InterlockedAdd( mVisibleCount, 1 );

            if ( index < ( parameters.mOptions & kGeometryOpaqueCountMask ) ) {
                InterlockedAdd( mOpaqueCount, 1 );
            }
        }
    }

    if ( countsEnabled ) {
        GroupMemoryBarrierWithGroupSync();

        if ( local == 0 ) {
            RWBufferReference<uint2> totals = ( RWBufferReference<uint2> )(
                parameters.mOutput.address + GetGeometryGroupCountOffset( parameters.mCount ) );
            totals[group.x] = uint2( mVisibleCount, mOpaqueCount );
        }
    }
}
