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

// Transport limits and sampling conventions, grouped separately from algorithms.
// Values shared with CPU configuration retain their existing numerical values.

#pragma once

// Hardware stages provide intersections; raygen implements PBRT's Li() loop.
// https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Better_Path_Tracer
static const float RAY_MISS_DISTANCE = -1.0;
static const float RAY_MAX_DISTANCE = 1e30;
static const uint RAY_ALL_INSTANCES = 0xffu;
static const uint MAX_OCCLUSION_HISTORY_SAMPLES = 4096u;

// CPU counterparts: RayTracing.hh flags, kHybridHistoryLimit and
// RayTracingConfiguration::kMaxShadowSamplesPerFrame. Direct history is
// independent of the indirect SPP counter, including when NRD is enabled.
static const uint kHybridReflectionsOption = 1u << 0;
static const uint kHybridGiOption = 1u << 1;
static const uint kHybridShadowHistoryOption = 1u << 2;
static const uint kHybridShadowHistoryLimit = 256u;
static const uint kMaxHybridShadowSamplesPerFrame = 16u;

static const float PI = 3.141592653589793;
static const float INV_PI = 1.0 / PI;
static const float INV_FOUR_PI = 1.0 / ( 4.0 * PI );
static const uint DIFFUSE = 1u;
static const uint SPECULAR = 2u;
static const uint ALL_LOBES = DIFFUSE | SPECULAR;
// Serialized ShadingModel IDs; preserve the original material enum values.
static const uint MATERIAL_PBR = 0u;
static const uint MATERIAL_CLEAR_COAT = 1u;
static const uint MATERIAL_SUBSURFACE = 5u;
static const uint MATERIAL_DIELECTRIC = 6u;
static const uint MATERIAL_CONDUCTOR = 7u;
static const uint MATERIAL_UNLIT = 8u;
static const uint MATERIAL_HAIR = 9u;   // Chiang fibre BSDF on traced strands ( pbrt/Hair.slang, kHairMaterialModel )
static const uint MATERIAL_MEDIUM = 0xfffffffeu; // An interaction inside a volume, not a material model.

// ZSobol sequence length per pixel ( a power of two, the default accumulation cap ): samples past
// it continue in a newly scrambled block.
static const uint kPathSequenceLog2 = 12;
static const uint kPathSequenceLength = 1u << kPathSequenceLog2;

// Salt that keeps the ambient-occlusion stream independent of the transport stream.
static const uint OCCLUSION_SEED_SALT = 0x85ebca6bu;

// Fixed path-local medium capacity and traversal/roulette thresholds preserve the existing budget.
static const uint kPathMediumStackCapacity = 8;
static const uint kPathBoundaryCrossingLimit = 256;
static const uint kPathRouletteStartDepth = 2;
// Highest survival chance once roulette applies: bright paths ( white walls, glass ) also end
// at some point instead of running to the bounce cap, which shortens the slowest lane of a warp.
static const float kPathRouletteSurvivalCap = 0.95;

// Per-scene specialization, as vk_gltf_renderer's "Optimize Shader" ( its MAT_EXT_* gates ): the
// renderer compiles the path tracer again with MKT_PATH_FEATURES set to the features its scene uses,
// and the code behind every other feature folds away. A megakernel's registers follow its largest
// code path, so a scene of plain opaque materials stops paying for hair, subsurface scattering or
// volumes. Without the macro every feature is compiled: the universal shader, which traces while a
// specialized one builds. Mirrored by kPathFeature* in RayTracing.hh.
#if !defined( MKT_PATH_FEATURES )
#define MKT_PATH_FEATURES 0xffffffffu
#endif

static const uint kPathFeatures = MKT_PATH_FEATURES;
static const uint kPathFeatureSheen = 1u << 0;         // KHR_materials_sheen
static const uint kPathFeatureClearCoat = 1u << 1;     // the clear coat model ( KHR_materials_clearcoat )
static const uint kPathFeatureIridescence = 1u << 2;   // KHR_materials_iridescence
static const uint kPathFeatureSpecular = 1u << 3;      // KHR_materials_specular and the specular-glossiness workflow
static const uint kPathFeatureTransmission = 1u << 4;  // dielectrics: refraction, thin walls, interior media
static const uint kPathFeatureSubsurface = 1u << 5;    // BSSRDF entry and exit
static const uint kPathFeatureHair = 1u << 6;          // traced strands and the Chiang fibre BSDF
static const uint kPathFeatureTerrain = 1u << 7;       // traced terrain layers
static const uint kPathFeatureMaterialGraph = 1u << 8; // material graphs on meshes
static const uint kPathFeatureVolumes = 1u << 9;       // fog and cloud volumes ( delta and ratio tracking )
static const uint kPathFeatureAtmosphere = 1u << 10;   // the planetary atmosphere's air and sun
static const uint kPathFeatureDiffuseRoughness = 1u << 11;// EON diffuse ( OpenPBR base_diffuse_roughness )
static const uint kPathFeatureAnisotropy = 1u << 12;   // anisotropic specular lobes along the surface tangent
static const uint kPathFeatureDispersion = 1u << 13;   // dielectric dispersion, spectral rendering only

static const bool kPathSheen = ( kPathFeatures & kPathFeatureSheen ) != 0;
static const bool kPathClearCoat = ( kPathFeatures & kPathFeatureClearCoat ) != 0;
static const bool kPathIridescence = ( kPathFeatures & kPathFeatureIridescence ) != 0;
static const bool kPathSpecular = ( kPathFeatures & kPathFeatureSpecular ) != 0;
static const bool kPathTransmission = ( kPathFeatures & kPathFeatureTransmission ) != 0;
static const bool kPathSubsurface = ( kPathFeatures & kPathFeatureSubsurface ) != 0;
static const bool kPathHair = ( kPathFeatures & kPathFeatureHair ) != 0;
static const bool kPathTerrain = ( kPathFeatures & kPathFeatureTerrain ) != 0;
static const bool kPathMaterialGraph = ( kPathFeatures & kPathFeatureMaterialGraph ) != 0;
static const bool kPathVolumes = ( kPathFeatures & kPathFeatureVolumes ) != 0;
static const bool kPathAtmosphere = ( kPathFeatures & kPathFeatureAtmosphere ) != 0;
static const bool kPathDiffuseRoughness = ( kPathFeatures & kPathFeatureDiffuseRoughness ) != 0;
static const bool kPathAnisotropy = ( kPathFeatures & kPathFeatureAnisotropy ) != 0;
static const bool kPathDispersion = ( kPathFeatures & kPathFeatureDispersion ) != 0;

// A subsurface entry refracts through the same dielectric interface as glass.
static const bool kPathDielectric = kPathTransmission || kPathSubsurface;

// RGB channel mixtures sample one of three extinction/diffusion channels.
static const uint kRgbChannelCount = 3u;
// FP16 denoiser guides reserve headroom below 65504; distance and radiance have
// distinct units even though their existing clamps happen to share this value.
static const float kMaxDenoiserHitDistance = 60000.0;
static const float kMaxEnvironmentRadiance = 60000.0;
static const uint kInvalidVolumeIndex = 0xffffffffu;
static const float2 kPixelCenter = float2( 0.5 );
static const uint kHybridLobeCount = 2u;
static const uint kHybridDiffuseLobeIndex = 0u;
// All ray stages use one triangle hit group and one miss record in the SBT.
static const uint kSurfaceHitGroupOffset = 0u;
static const uint kGeometryHitGroupStride = 1u;
static const uint kSurfaceMissShaderIndex = 0u;

// Preserve the existing tangent frame's pole switch and GGX roughness floors.
static const float kShadingFramePoleCosine = 0.99999;
static const float kSmoothInterfaceRoughness = 0.01;
static const float kMinOpaqueGGXAlpha = 0.000625;
static const float kMinDielectricGGXAlpha = 1e-6;

// glTF AlphaMode values, matching the uploaded material record.
static const uint kAlphaModeOpaque = 0u;
static const uint kAlphaModeMask = 1u;
static const uint kAlphaModeBlend = 2u;
