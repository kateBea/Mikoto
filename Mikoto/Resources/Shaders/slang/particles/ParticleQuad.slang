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

// Where the corners of a particle's quad stand, for every renderer:
//   camera:     in the view plane, spun by the particle rotation;
//   velocity:   the quad's height along the velocity, its width facing the camera;
//   fixed axis: in the plane normal to a world axis, spun by the rotation.
// The pivot moves the quad so that point of it sits on the particle.

#pragma once

// ParticleFacing ( ParticleTypes.hh ).
static const uint kParticleFacingCamera = 0;
static const uint kParticleFacingVelocity = 1;
static const uint kParticleFacingFixedAxis = 2;

static const float kMinimumSpeed = 0.0001;
static const float kNearlyVertical = 0.99;

static const uint kParticleCorners = 6;

struct ParticleQuad {
    float3 mPosition;
    float mSize;    // the quad's height
    float3 mVelocity;
    float mRotation;// radians
    float3 mAxis;
    float mAspect;  // width over height
    float2 mPivot;  // ( 0.5, 0.5 ) is the centre; ( 0, 0 ) puts the bottom left corner on the particle
    uint mFacing;
};

// The view plane's axes and the eye.
struct ParticleView {
    float3 mRight;
    float3 mUp;
    float3 mPosition;
};

// Two triangles over ( -1, -1 ) to ( 1, 1 ).
float2 GetParticleCorner( uint vertexID ) {
    static const float2 corners[kParticleCorners] = { float2( -1, -1 ), float2( 1, -1 ), float2( 1, 1 ),
        float2( -1, -1 ), float2( 1, 1 ), float2( -1, 1 ) };
    return corners[vertexID];
}

float2 RotateParticle( float2 value, float angle ) {
    float s;
    float c;
    sincos( angle, s, c );
    return float2( c * value.x - s * value.y, s * value.x + c * value.y );
}

// The plane the quad lies in, before the rotation.
void GetParticleAxes( ParticleQuad quad, ParticleView view, out float3 right, out float3 up ) {
    right = view.mRight;
    up = view.mUp;

    if ( quad.mFacing == kParticleFacingVelocity ) {
        // Height along the velocity; the width turns towards the camera around it.
        float3 toCamera = normalize( view.mPosition - quad.mPosition );
        float speed = length( quad.mVelocity );
        up = speed > kMinimumSpeed ? quad.mVelocity / speed : float3( 0, 1, 0 );
        right = cross( up, toCamera );
        right = length( right ) > kMinimumSpeed ? normalize( right ) : float3( 1, 0, 0 );
    }
    else if ( quad.mFacing == kParticleFacingFixedAxis ) {
        // Any basis of the plane normal to the axis, in which the rotation spins the quad.
        float3 helper = abs( quad.mAxis.y ) < kNearlyVertical ? float3( 0, 1, 0 ) : float3( 1, 0, 0 );
        right = normalize( cross( helper, quad.mAxis ) );
        up = cross( quad.mAxis, right );
    }
}

// Quads along their velocity don't spin.
float GetParticleRotation( ParticleQuad quad ) {
    return quad.mFacing == kParticleFacingVelocity ? 0.0 : quad.mRotation;
}

float3 GetParticleCornerPosition( ParticleQuad quad, ParticleView view, float2 corner ) {
    float3 right;
    float3 up;
    GetParticleAxes( quad, view, right, up );
    float2 local = RotateParticle( corner + 1.0 - 2.0 * quad.mPivot, GetParticleRotation( quad ) );
    return quad.mPosition + ( right * local.x * quad.mAspect + up * local.y ) * quad.mSize * 0.5;
}
