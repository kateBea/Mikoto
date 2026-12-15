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

// OpenPBR's coat ( phase 34i ) for raster and path tracing: an absorbing dielectric layer of index
// n_c over the base, weighted by w. Besides its own specular lobe it changes the light that
// reaches the base:
//
//   base x lerp( 1, T^2, w ) x lerp( 1, Delta, w d )         its tint ( coat_color ), then darkening
//   Delta = ( 1 - K ) / ( 1 - E_b K )                         light the coat traps over the base
//   K     = lerp( F( n.v ), 1 - ( 1 - E_F ) / n_c^2, r_b )    smooth base ( mirror ) to rough base ( diffuse )
//   E_F   = 2 FM1( 1 / n_c )                                  Fresnel averaged over the hemisphere
//
// with d = coat_darkening, E_b the base's albedo and r_b its roughness. The spec's r_b mixes the
// dielectric and metallic roughness; here a dielectric base counts as fully rough ( its diffuse
// lobe dominates the trapped light ) and a metal uses its specular roughness.
// https://academysoftwarefoundation.github.io/OpenPBR/
// FM1 is PBRT's polynomial fit of the first Fresnel moment, for eta < 1 ( 11.4.1 ):
// https://pbr-book.org/4ed/Volume_Scattering/The_BSSRDF

#pragma once

// Schlick's normal-incidence reflectance from the coat's index: F0 = ( ( n - 1 ) / ( n + 1 ) )^2.
float GetCoatF0( float ior ) {
    float ratio = ( ior - 1.0 ) / ( ior + 1.0 );
    return ratio * ratio;
}

// F( cos ) = F0 + ( 1 - F0 ) ( 1 - cos )^5.
float GetCoatFresnel( float cosine, float f0 ) {
    return f0 + ( 1.0 - f0 ) * pow( 1.0 - saturate( cosine ), 5.0 );
}

// The first Fresnel moment, int_0^1 F( mu, eta ) mu dmu, for eta < 1.
float GetFresnelMoment1( float eta ) {
    float eta2 = eta * eta;
    float eta3 = eta2 * eta;
    float eta4 = eta3 * eta;
    float eta5 = eta4 * eta;
    return 0.45966 - 1.73965 * eta + 3.37668 * eta2 - 3.904945 * eta3 + 2.49277 * eta4 - 0.68441 * eta5;
}

// The darkening factor lerp( 1, Delta, w d ) for a coat of index @p ior over a base of albedo
// @p baseAlbedo and roughness @p baseRoughness, seen at n.v = @p cosView.
float GetCoatDarkening( float ior, float darkening, float weight, float baseAlbedo, float baseRoughness, float cosView ) {
    float eta = max( ior, 1.0 );
    float averageFresnel = 2.0 * GetFresnelMoment1( 1.0 / eta );
    float rough = 1.0 - ( 1.0 - averageFresnel ) / ( eta * eta );
    float smooth = GetCoatFresnel( cosView, GetCoatF0( eta ) );
    float k = lerp( smooth, rough, saturate( baseRoughness ) );
    float delta = ( 1.0 - k ) / max( 1.0 - saturate( baseAlbedo ) * k, 1e-4 );
    return lerp( 1.0, delta, saturate( weight * darkening ) );
}
