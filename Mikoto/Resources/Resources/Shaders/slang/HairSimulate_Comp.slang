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

// One step of a guide strand ( HairWorld, phase 35b ), one thread per guide.
//
// The pose of point i is its rest position in the strand's root frame F ( the groom's transform,
// or its skinned root ): t_i = F r_i. The first kPinnedPoints follow the pose exactly, which keeps
// the strand leaving the scalp along its rest direction. The others take a Verlet step
//
//   v   = ( x - x_prev ) ( dt / dt_prev ) ( 1 - damping )
//   x' = x + v + a dt^2,     a = g + k ( w - v / dt )
//
// with gravity g and linear drag k toward the wind w ( plus turbulence ). Then, per iteration:
//
//   global shape:  x_i += s_g w_i ( t_i - x_i ),   w_i = saturate( 1 - u_i / kGlobalShapeRange )
//   local shape:   x_i += s_l ( x_{i-1} + R_i F ( r_i - r_{i-1} ) - x_i )
//   length:        x_i  = x_{i-1} + L_i ( x_i - x_{i-1} ) / | x_i - x_{i-1} |   ( follow the leader )
//   collision:     points inside the sphere or a body capsule move to its surface
//
// Follow the leader keeps every segment's rest length in one pass from the root, but moves mass
// unevenly; its velocity correction ( Mueller et al. 2012, "Fast Simulation of Inextensible
// Hair and Fur", eq. 9 ) moves each point's previous position by s d_{i+1}, the next point's
// correction. Local and global shape constraints follow AMD TressFX ( Han and Harada 2012,
// "Real-time Hair Simulation with Efficient Hair Style Preservation" ):
//
// - Global shape matching only holds the part of the strand near the root: u_i is how far point i
//   is along the strand ( 0 at the last pinned point, 1 at the tip ), and the pull fades to zero
//   at kGlobalShapeRange. Holding every point at its rest pose would pin the tips against the wind.
// - Local shape keeps each segment's rest bend relative to its parent, not its rest direction:
//   R_i is the shortest rotation taking the parent segment's posed rest direction to its current
//   direction. The style is kept while the strand as a whole swings.

#include "base/Hair_Types.slang"

MKT_DECLARE_PUSH_CONSTANT( HairParameters, parameters );

static const uint kPinnedPoints = 2;
static const float kGlobalShapeRange = 0.3;

// 1 + cos of the angle below which two directions count as opposite: their shortest rotation has
// no defined axis.
static const float kOppositeDirectionLimit = 1e-4;
static const float kDirectionEpsilon = 1e-9;
static const float kFollowTheLeaderDamping = 0.9;

// Turbulence: gusts change the wind's strength by up to kGustStrength and turn it by up to
// kSwirlStrength of its speed, over features kTurbulenceScale metres wide drifting at
// kTurbulenceSpeed.
static const float kGustStrength = 0.6;
static const float kSwirlStrength = 0.35;
static const float kTurbulenceScale = 0.6;
static const float kTurbulenceSpeed = 1.3;

float HairHash( int3 cell ) {
    uint3 v = uint3( cell ) * uint3( 1597334677u, 3812015801u, 2798796415u );
    uint h = ( v.x ^ v.y ^ v.z ) * 1597334677u;
    return float( h >> 8 ) / 16777216.0;
}

// Trilinear value noise in [ 0, 1 ] with a smoothstep fade.
float HairValueNoise( float3 p ) {
    int3 cell = int3( floor( p ) );
    float3 f = p - floor( p );
    float3 u = f * f * ( 3.0 - 2.0 * f );

    float x00 = lerp( HairHash( cell ), HairHash( cell + int3( 1, 0, 0 ) ), u.x );
    float x10 = lerp( HairHash( cell + int3( 0, 1, 0 ) ), HairHash( cell + int3( 1, 1, 0 ) ), u.x );
    float x01 = lerp( HairHash( cell + int3( 0, 0, 1 ) ), HairHash( cell + int3( 1, 0, 1 ) ), u.x );
    float x11 = lerp( HairHash( cell + int3( 0, 1, 1 ) ), HairHash( cell + int3( 1, 1, 1 ) ), u.x );

    return lerp( lerp( x00, x10, u.y ), lerp( x01, x11, u.y ), u.z );
}

float3 HairWind( HairGroomRecord groom, float3 position ) {
    float3 wind = groom.mWind.xyz;
    float speed = length( wind );

    if ( speed <= 0.0 ) {
        return 0.0;
    }

    float3 q = position / kTurbulenceScale + groom.mStep.z * kTurbulenceSpeed;
    float3 noise = float3( HairValueNoise( q ), HairValueNoise( q + 31.7 ), HairValueNoise( q + 63.1 ) ) * 2.0 - 1.0;
    return wind * ( 1.0 + kGustStrength * noise.x ) + speed * kSwirlStrength * noise;
}

// Rotates v by the shortest rotation taking unit direction a to unit direction b ( Rodrigues ). With
// axis = a x b = k sin theta and c = a . b = cos theta:
//   R v = v c + ( axis x v ) + axis ( axis . v ) / ( 1 + c )
// since ( 1 - c ) k ( k . v ) = sin^2 theta k ( k . v ) / ( 1 + c ).
float3 RotateBetween( float3 a, float3 b, float3 v ) {
    float c = dot( a, b );

    if ( 1.0 + c < kOppositeDirectionLimit ) {
        return v;
    }

    float3 axis = cross( a, b );
    return v * c + cross( axis, v ) + axis * ( dot( axis, v ) / ( 1.0 + c ) );
}

float3 SafeNormalize( float3 v ) {
    return v / max( length( v ), kDirectionEpsilon );
}

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    uint strandIndex = LoadBufferValue<uint>( parameters.mGuides, index * sizeof( uint ) );
    HairStrandRecord strand = LoadHairStrand( parameters.mStrands, strandIndex );
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, strand.mGroom );
    float4x4 frame = HairRootFrame( strand, groom, parameters.mFrames );
    float scale = HairFrameScale( frame );

    uint count = min( groom.mLayout.z, kHairMaximumPoints );
    uint first = HairFirstPoint( groom, strandIndex );

    bool reset = ( groom.mOptions.x & kHairResetBit ) != 0;
    bool simulate = ( groom.mOptions.x & kHairSimulateBit ) != 0 && !reset;
    float step = groom.mStep.x;
    float ratio = groom.mStep.y;
    float damping = groom.mSimulation.x;
    float3 gravity = float3( 0.0, -groom.mSimulation.w, 0.0 );

    RWBufferReference<float4> positions = ( RWBufferReference<float4> )parameters.mPositions;
    RWBufferReference<float4> previous = ( RWBufferReference<float4> )parameters.mPrevious;

    float3 x[kHairMaximumPoints];
    float3 corrections[kHairMaximumPoints];

    // Integrate.
    for ( uint i = 0; i < count; ++i ) {
        float3 target = mul( frame, float4( LoadBufferValue<float4>( parameters.mRest, ( first + i ) * sizeof( float4 ) ).xyz, 1.0 ) ).xyz;
        corrections[i] = 0.0;

        if ( !simulate || i < kPinnedPoints ) {
            x[i] = target;
            previous[first + i] = float4( reset ? target : positions[first + i].xyz, 0.0 );
            continue;
        }

        float3 current = positions[first + i].xyz;
        float3 velocity = ( current - previous[first + i].xyz ) * ratio * ( 1.0 - damping );
        float3 acceleration = gravity;

        if ( step > 0.0 ) {
            acceleration += groom.mWind.w * ( HairWind( groom, current ) - velocity / step );
        }

        x[i] = current + velocity + acceleration * step * step;
        previous[first + i] = float4( current, 0.0 );
    }

    // Constrain.
    if ( simulate ) {
        float globalStiffness = groom.mSimulation.z;
        float localStiffness = groom.mSimulation.y;
        float3 centre = groom.mCollision.xyz;
        float radius = groom.mCollision.w;
        float freeSegments = max( float( count - kPinnedPoints ), 1.0 );

        for ( uint iteration = 0; iteration < groom.mOptions.y; ++iteration ) {
            float3 restGrandparent = LoadBufferValue<float4>( parameters.mRest, ( first + kPinnedPoints - 2 ) * sizeof( float4 ) ).xyz;
            float3 restPrevious = LoadBufferValue<float4>( parameters.mRest, ( first + kPinnedPoints - 1 ) * sizeof( float4 ) ).xyz;

            for ( uint i = kPinnedPoints; i < count; ++i ) {
                float4 rest = LoadBufferValue<float4>( parameters.mRest, ( first + i ) * sizeof( float4 ) );
                float3 target = mul( frame, float4( rest.xyz, 1.0 ) ).xyz;
                float3 segment = mul( frame, float4( rest.xyz - restPrevious, 0.0 ) ).xyz;
                float3 parentRest = mul( frame, float4( restPrevious - restGrandparent, 0.0 ) ).xyz;
                float3 parentNow = x[i - 1] - x[i - 2];
                restGrandparent = restPrevious;
                restPrevious = rest.xyz;

                float along = float( i - kPinnedPoints + 1 ) / freeSegments;
                float globalWeight = globalStiffness * saturate( 1.0 - along / kGlobalShapeRange );
                float3 bent = RotateBetween( SafeNormalize( parentRest ), SafeNormalize( parentNow ), segment );

                x[i] += globalWeight * ( target - x[i] );
                x[i] += localStiffness * ( x[i - 1] + bent - x[i] );

                float3 constrained = x[i - 1] + normalize( x[i] - x[i - 1] + 1e-9 ) * length( segment );

                if ( radius > 0.0 ) {
                    float3 offset = constrained - centre;
                    float reach = radius + rest.w * scale;

                    if ( dot( offset, offset ) < reach * reach ) {
                        constrained = centre + normalize( offset + 1e-9 ) * reach;
                    }
                }

                // Body capsules: a point closer to the segment A B than the capsule's radius
                // moves out along the shortest way, from the segment's nearest point
                // c = A + saturate( ( p - A ) . ( B - A ) / | B - A |^2 ) ( B - A ).
                for ( uint capsule = 0; capsule < min( groom.mOptions.w, kHairMaxCapsules ); ++capsule ) {
                    float4 endA = groom.mCapsules[2 * capsule];
                    float3 endB = groom.mCapsules[2 * capsule + 1].xyz;
                    float3 axis = endB - endA.xyz;
                    float along = saturate( dot( constrained - endA.xyz, axis ) / max( dot( axis, axis ), 1e-12 ) );
                    float3 offset = constrained - ( endA.xyz + along * axis );
                    float reach = endA.w + rest.w * scale;

                    if ( dot( offset, offset ) < reach * reach ) {
                        constrained = endA.xyz + along * axis + normalize( offset + 1e-9 ) * reach;
                    }
                }

                corrections[i] = constrained - x[i];
                x[i] = constrained;
            }
        }

        // Follow-the-leader velocity correction from the last iteration.
        for ( uint i = kPinnedPoints; i + 1 < count; ++i ) {
            previous[first + i] = float4( previous[first + i].xyz + kFollowTheLeaderDamping * corrections[i + 1], 0.0 );
        }
    }

    for ( uint i = 0; i < count; ++i ) {
        float radius = LoadBufferValue<float4>( parameters.mRest, ( first + i ) * sizeof( float4 ) ).w * scale;
        positions[first + i] = float4( x[i], radius );
    }
}
