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

// What ShaderToy gives a shader, under the names it has there, and the names of GLSL. ShaderToy.slang and
// ShaderToyBuffer.slang include it.

#pragma once

#include "Mikoto.slang"

struct ToyInputs {
    float4 clock; // seconds, seconds of this frame, number of the frame, frames in a second
    float4 mouse; // as iMouse, but from 0 to 1
    float4 date;
    float2 size; // of the buffer; zero for the picture, which is as large as the view
    float2 drag;
    Texture channel0;
    Texture channel1;
    Texture channel2;
    Texture channel3;
#if defined( TOY_BUFFER )
    RWTexture result; // A parameter that is written has to be set, and a picture has none.
#endif
};
MKT_SHADER_PARAMETERS( ToyInputs, toy );

// The demo's script sets all of them. Without it, as in the editor's Shaders panel, there is no date, and the engine's own
// time and sizes take their place.
bool HasToyScript() {
    return toy.date.x > 0;
}

// The size of the picture in pixels.
float3 GetToyResolution() {
#if defined( TOY_BUFFER )
    return float3( HasToyScript() ? toy.size : float2( toy.result.GetSize() ), 1 );
#else
    return float3( GetViewSize(), 1 );
#endif
}

float4 GetToyClock() {
    const float delta = GetDeltaTime();
    const float frame = GetTime() > 0 ? GetFrameIndex() : 0; // The engine's has counted since it started.
    return HasToyScript() ? toy.clock : float4( GetTime(), delta, frame, delta > 0 ? 1 / delta : 0 );
}

#define iResolution GetToyResolution()
#define iTime GetToyClock().x
#define iTimeDelta GetToyClock().y
#define iFrame int( GetToyClock().z )
#define iFrameRate GetToyClock().w

// xy is where the mouse was while its button was down. zw is where it was pressed; z is negative once it is let go, and w
// is only positive in the frame in which it is pressed.
#define iMouse ( toy.mouse * iResolution.xyxy )

// Not on ShaderToy: how far the mouse was dragged since the toy started, in widths and heights of the picture. What is turned
// with it stays where it was let go, and goes on from there.
#define iDrag toy.drag

// Year, month from 0, day, seconds of the day.
#define iDate toy.date

// Of a toy with a buffer, iChannel0 is the buffer. The others are images that the Inspector chooses.
#define iChannel0 toy.channel0
#define iChannel1 toy.channel1
#define iChannel2 toy.channel2
#define iChannel3 toy.channel3

// GLSL's names.

typealias vec2 = float2;
typealias vec3 = float3;
typealias vec4 = float4;
typealias ivec2 = int2;
typealias ivec3 = int3;
typealias ivec4 = int4;
typealias uvec2 = uint2;
typealias uvec3 = uint3;
typealias uvec4 = uint4;

#define mix lerp
#define fract frac
#define dFdx ddx
#define dFdy ddy
#define inversesqrt rsqrt

// GLSL's remainder is never negative, other than that of fmod.
float mod( float value, float divisor ) {
    return value - divisor * floor( value / divisor );
}

__generic<let N : int>
vector<float, N> mod( vector<float, N> value, vector<float, N> divisor ) {
    return value - divisor * floor( value / divisor );
}

__generic<let N : int>
vector<float, N> mod( vector<float, N> value, float divisor ) {
    return value - divisor * floor( value / divisor );
}

float atan( float y, float x ) {
    return atan2( y, x );
}

// GLSL's matrices are written column by column, and Slang's row by row. So they are types of their own, whose rows are what
// GLSL calls columns.

struct mat2 {
    float2x2 columns;

    __init( float value ) {
        columns = float2x2( value, 0, 0, value );
    }

    __init( float a, float b, float c, float d ) {
        columns = float2x2( a, b, c, d );
    }

    __init( float2 first, float2 second ) {
        columns = float2x2( first, second );
    }

    __subscript( int column ) -> float2 {
        get {
            return columns[column];
        }
        set {
            columns[column] = newValue;
        }
    }
};

mat2 MakeMatrix( float2x2 columns ) {
    mat2 result = mat2( 0 );
    result.columns = columns;
    return result;
}

float2 operator*( mat2 left, float2 right ) {
    return mul( right, left.columns );
}

float2 operator*( float2 left, mat2 right ) {
    return mul( right.columns, left );
}

mat2 operator*( mat2 left, mat2 right ) {
    return MakeMatrix( mul( right.columns, left.columns ) );
}

mat2 operator*( mat2 left, float right ) {
    return MakeMatrix( left.columns * right );
}

mat2 operator*( float left, mat2 right ) {
    return MakeMatrix( right.columns * left );
}

mat2 operator+( mat2 left, mat2 right ) {
    return MakeMatrix( left.columns + right.columns );
}

void operator*=( inout float2 left, mat2 right ) {
    left = left * right;
}

void operator*=( inout mat2 left, mat2 right ) {
    left = left * right;
}

mat2 transpose( mat2 matrix ) {
    return MakeMatrix( transpose( matrix.columns ) );
}

float determinant( mat2 matrix ) {
    return determinant( matrix.columns );
}

struct mat3 {
    float3x3 columns;

    __init( float value ) {
        columns = float3x3( value, 0, 0, 0, value, 0, 0, 0, value );
    }

    __init( float a, float b, float c, float d, float e, float f, float g, float h, float i ) {
        columns = float3x3( a, b, c, d, e, f, g, h, i );
    }

    __init( float3 first, float3 second, float3 third ) {
        columns = float3x3( first, second, third );
    }

    __subscript( int column ) -> float3 {
        get {
            return columns[column];
        }
        set {
            columns[column] = newValue;
        }
    }
};

mat3 MakeMatrix( float3x3 columns ) {
    mat3 result = mat3( 0 );
    result.columns = columns;
    return result;
}

float3 operator*( mat3 left, float3 right ) {
    return mul( right, left.columns );
}

float3 operator*( float3 left, mat3 right ) {
    return mul( right.columns, left );
}

mat3 operator*( mat3 left, mat3 right ) {
    return MakeMatrix( mul( right.columns, left.columns ) );
}

mat3 operator*( mat3 left, float right ) {
    return MakeMatrix( left.columns * right );
}

mat3 operator*( float left, mat3 right ) {
    return MakeMatrix( right.columns * left );
}

mat3 operator+( mat3 left, mat3 right ) {
    return MakeMatrix( left.columns + right.columns );
}

void operator*=( inout float3 left, mat3 right ) {
    left = left * right;
}

void operator*=( inout mat3 left, mat3 right ) {
    left = left * right;
}

mat3 transpose( mat3 matrix ) {
    return MakeMatrix( transpose( matrix.columns ) );
}

float determinant( mat3 matrix ) {
    return determinant( matrix.columns );
}

struct mat4 {
    float4x4 columns;

    __init( float value ) {
        columns = float4x4( value, 0, 0, 0, 0, value, 0, 0, 0, 0, value, 0, 0, 0, 0, value );
    }

    __init( float a, float b, float c, float d, float e, float f, float g, float h, float i, float j, float k, float l, float m, float n, float o, float p ) {
        columns = float4x4( a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p );
    }

    __init( float4 first, float4 second, float4 third, float4 fourth ) {
        columns = float4x4( first, second, third, fourth );
    }

    __subscript( int column ) -> float4 {
        get {
            return columns[column];
        }
        set {
            columns[column] = newValue;
        }
    }
};

mat4 MakeMatrix( float4x4 columns ) {
    mat4 result = mat4( 0 );
    result.columns = columns;
    return result;
}

float4 operator*( mat4 left, float4 right ) {
    return mul( right, left.columns );
}

float4 operator*( float4 left, mat4 right ) {
    return mul( right.columns, left );
}

mat4 operator*( mat4 left, mat4 right ) {
    return MakeMatrix( mul( right.columns, left.columns ) );
}

mat4 operator*( mat4 left, float right ) {
    return MakeMatrix( left.columns * right );
}

mat4 operator*( float left, mat4 right ) {
    return MakeMatrix( right.columns * left );
}

mat4 operator+( mat4 left, mat4 right ) {
    return MakeMatrix( left.columns + right.columns );
}

void operator*=( inout float4 left, mat4 right ) {
    left = left * right;
}

void operator*=( inout mat4 left, mat4 right ) {
    left = left * right;
}

mat4 transpose( mat4 matrix ) {
    return MakeMatrix( transpose( matrix.columns ) );
}

float determinant( mat4 matrix ) {
    return determinant( matrix.columns );
}

// In ShaderToy, 0 is at the bottom of a picture.
float4 texture( Texture image, float2 uv, float mip = 0 ) {
    return image.Sample( float2( uv.x, 1 - uv.y ), Sampling::LinearWrap, mip );
}

float4 textureLod( Texture image, float2 uv, float mip ) {
    return texture( image, uv, mip );
}

float4 texelFetch( Texture image, int2 pixel, int mip ) {
    return image.Load( int2( pixel.x, int( image.GetSize().y >> mip ) - 1 - pixel.y ), mip );
}

int2 textureSize( Texture image, int mip ) {
    return int2( image.GetSize() >> mip );
}
