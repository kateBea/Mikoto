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

#pragma once

// KHR_materials_sheen
// Charlie distribution and the full fitted visibility term from Conty/Kulla.
// Ashikhmin visibility is an authoring/performance alternative, not the default.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_sheen#implementation-notes
static const float SheenPi = 3.141592653589793;
static const float SheenMinimumRoughness = 0.001;
static const float SheenMinimumCosine = 1e-6;

float GetSheenDistribution( float normalHalf, float roughness ) {
    float alpha = max( roughness * roughness, SheenMinimumRoughness * SheenMinimumRoughness );
    float inverseAlpha = 1.0 / alpha;
    return ( 2.0 + inverseAlpha ) * pow( saturate( 1.0 - normalHalf * normalHalf ), 0.5 * inverseAlpha ) / ( 2.0 * SheenPi );
}

float GetSheenLambdaFit( float cosine, float alpha ) {
    float blend = ( 1.0 - alpha ) * ( 1.0 - alpha );
    // These coefficients are the published Charlie masking fit, not artist controls.
    float a = lerp( 21.5473, 25.3245, blend );
    float b = lerp( 3.82987, 3.32435, blend );
    float c = lerp( 0.19823, 0.16801, blend );
    float d = lerp( -1.97760, -1.27393, blend );
    float e = lerp( -4.32054, -4.85967, blend );
    return a / ( 1.0 + b * pow( saturate( cosine ), c ) ) + d * cosine + e;
}

float GetSheenLambda( float cosine, float alpha ) {
    return cosine < 0.5 ? exp( GetSheenLambdaFit( cosine, alpha ) ) :
        exp( 2.0 * GetSheenLambdaFit( 0.5, alpha ) - GetSheenLambdaFit( 1.0 - cosine, alpha ) );
}

float GetSheenVisibility( float normalView, float normalLight, float roughness, bool useSimplerVisibilityTerm ) {
    if ( useSimplerVisibilityTerm ) {
        return 1.0 / max( 4.0 * ( normalLight + normalView - normalLight * normalView ), SheenMinimumCosine );
    }

    float alpha = max( roughness * roughness, SheenMinimumRoughness * SheenMinimumRoughness );
    // Match the Khronos sample renderer's grazing-angle bound on the fitted
    // Charlie visibility. Without it, nearly smooth microfibres produce large
    // retroreflection spikes and unstable directional-albedo integrals.
    // https://github.com/KhronosGroup/glTF-Sample-Renderer/blob/main/source/Renderer/shaders/brdf.glsl#L117-L123
    return saturate( 1.0 / max( ( 1.0 + GetSheenLambda( normalView, alpha ) + GetSheenLambda( normalLight, alpha ) ) *
        ( 4.0 * normalView * normalLight ), SheenMinimumCosine ) );
}

float GetSheenBRDF( float normalView, float normalLight, float normalHalf, float roughness, bool useSimplerVisibilityTerm ) {
    if ( normalView <= 0.0 || normalLight <= 0.0 ) {
        return 0.0;
    }

    return GetSheenDistribution( normalHalf, roughness ) *
        GetSheenVisibility( normalView, normalLight, roughness, useSimplerVisibilityTerm );
}

float3 SampleSheenHalfVector( float2 sample, float roughness ) {
    // Invert the projected Charlie NDF, p(h) = D(h) * NdotH. The ray tracer
    // converts this density to a reflection-direction PDF using 1/(4 VdotH).
    float alpha = max( roughness * roughness, SheenMinimumRoughness * SheenMinimumRoughness );
    float sine = pow( max( sample.x, 1e-8 ), alpha / ( 2.0 * alpha + 1.0 ) );
    float phi = 2.0 * SheenPi * sample.y;
    return float3( sine * cos( phi ), sine * sin( phi ), sqrt( max( 0.0, 1.0 - sine * sine ) ) );
}

float3 GetSheenLinearColor( float3 value ) {
    return select( value <= 0.04045, value / 12.92, pow( ( value + 0.055 ) / 1.055, 2.4 ) );
}
