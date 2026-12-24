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

#ifndef MIKOTO_RENDERER_TERRAN_GENERATION_HH
#define MIKOTO_RENDERER_TERRAN_GENERATION_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Asset.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Heightmap.hh>
#include <Assets/Image.hh>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>
#include <Material/ColorGradient.hh>

#include <Renderer/Grass/Grass.hh>
#include <Renderer/Terrain/TerrainMaps.hh>

namespace mikoto::renderer {

    using TerrainSector = core::float2;

    /** Heights are stored in units of the height scale; a terrain flatter than this counts as this. */
    inline constexpr core::f32 kSmallestHeightScale{ 0.001f };

    /** Metres a layer's height map can raise the ground. */
    inline constexpr core::f32 kLargestTerrainRelief{ 2.0f };

    /** Layers of noise, each finer and weaker than the last. */
    struct FBMSettings {
        core::f32 mFrequency{ 1.0f };
        core::f32 mAmplitude{ 1.0f };
        core::f32 mPersistence{ 0.5f };
        core::f32 mLacunarity{ 2.7f };
        core::u32 mOctaves{ 7 };

        MKT_NODISCARD auto operator==( const FBMSettings & ) const -> bool = default;
    };

    /** The noise a new terrain is made of. */
    struct TerrainNoiseSettings {
        FBMSettings mFBM{};
        core::f32 mPerlinFrequency{ 8.0f };
        core::f32 mPerlinAmplitude{ 1.0f };

        /** 0 = normalized fBm; 1 = the separate single-octave Perlin layer. */
        core::f32 mPerlinBlend{ 0.25f };
        core::float2 mOffset{};

        MKT_NODISCARD auto IsValid() const -> bool;
        MKT_NODISCARD auto operator==( const TerrainNoiseSettings & ) const -> bool = default;
    };

    /** How a ground layer meets its neighbors. */
    enum class LayerBlendType {
        eWeight,
        eAlpha,
        eHeight,
    };

    /** A ground material of a terrain. */
    struct TerrainLayerDescription : public core::ReferenceCounted<TerrainLayerDescription> {
        asset::AssetRef<asset::Texture> mAlbedo{};
        asset::AssetRef<asset::Texture> mNormal{};
        asset::AssetRef<asset::Texture> mHeight{};

        core::float2 mTiling{ 1.0f, 1.0f };
        core::f32 mRoughness{ 0.8f };

        LayerBlendType mBlendType{ LayerBlendType::eWeight };
    };

    using TerrainLayerHandle = core::Ref<TerrainLayerDescription>;

    /** A weight-blended landscape layer. UV scale is repeats per world metre. */
    struct TerrainSurfaceLayer {
        eastl::string mName{ "Layer" };
        
        asset::AssetRef<asset::Texture> mAlbedo{};
        asset::AssetRef<asset::Texture> mNormal{};
        asset::AssetRef<asset::Texture> mHeight{};
        
        core::float3 mTint{ 1.0f };
        core::float2 mUVScale{ .1f };
        core::float2 mHeightRange{ 0.0f, 1.0f };
        core::f32 mRoughness{ .8f };
        core::f32 mNormalStrength{ 1.0f };
        core::f32 mSlopeInfluence{};

        /**
         * How far white in the height map raises the ground near the camera, in metres. Only what is
         * drawn: nothing stands on it.
         */
        core::f32 mRelief{};

        /** Whether unpainted ground shows it by its height and slope. Other layers are only painted. */
        bool mIsAutomatic{ true };

        MKT_NODISCARD auto operator==( const TerrainSurfaceLayer & ) const -> bool = default;
    };

    /** How a terrain looks: its layers, their blending and its grass. */
    struct TerrainSurfaceSettings {
        TerrainSurfaceSettings();

        GrassSettings mGrass{};
        material::ColorGradientSettings mElevationGradient{ .mRange = core::float4{ 0.0f, 100.0f, 1.0f, 0.0f }, .mOptions = core::uint4{ 0u, 3u, 2u, 0u } };
        eastl::array<TerrainSurfaceLayer, kTerrainSurfaceLayerCount> mLayers{};
        
        core::f32 mBlendWidth{ .1f };
        core::f32 mHeightBlendWidth{ .2f };
        
        bool mHeightBlendEnabled{ true };
        bool mShowElevationColors{};
        /**
         * Bake the blended layers into a virtual texture ( TerrainVirtualTexture ) instead of
         * evaluating them per pixel.
         */
        bool mVirtualTexture{};

        /**
         * The decals the terrain receives: its decal layers ( scene::kDecalLayer* ) and the channels it
         * takes ( scene::kDecalChannel* ). Every bit set takes them all.
         */
        core::u32 mDecalLayers{ ~0u };
        core::u32 mDecalChannels{ ~0u };

        MKT_NODISCARD auto operator==( const TerrainSurfaceSettings & ) const -> bool = default;
    };

    /** A terrain's size, resolution and heights. */
    struct WorldDescription {
        /** Terrain origin (XZ) */
        TerrainSector mOrigin{ 0.0f, 0.0f };

        // Terrain topology
        core::u32 mQuadsPerSection{ 63 };
        core::u32 mSectionsPerComponent{ 1 };
        core::u32 mComponentsX{ 8 };
        core::u32 mComponentsY{ 8 };

        // Terrain scale
        float mVertexSpacing{ 1.0f };
        float mHeightScale{ 100.0f };
        float mBaseElevation{ 0.0f };

        // Linear RGB colors for the unlit elevation ramp.
        core::float3 mLowColor{ 0.06f, 0.22f, 0.08f };
        core::float3 mMiddleColor{ 0.42f, 0.32f, 0.14f };
        core::float3 mHighColor{ 0.90f, 0.93f, 0.96f };

        /** How heights are stored: 16 bits, or 32 for terrain so tall that their steps show. */
        asset::HeightPrecision mPrecision{ asset::HeightPrecision::e16Bit };

        MKT_NODISCARD auto GetQuadsPerComponent() const -> core::u32;
        MKT_NODISCARD auto GetResolutionX() const -> core::u32;
        MKT_NODISCARD auto GetResolutionY() const -> core::u32;
        MKT_NODISCARD auto GetTotalComponents() const -> core::u32;
        MKT_NODISCARD auto GetWorldSize() const -> TerrainSector;
    };

    /** Bound the resident grid before allocation or resolution calculations. */
    MKT_NODISCARD auto IsTerrainDescriptionValid( const WorldDescription &description ) -> bool;

    /** The layers unpainted ground shows, from its height ( in units of the height scale ) and slope. */
    MKT_NODISCARD auto GetAutomaticTerrainWeights( core::f32 height, core::f32 normalY, const TerrainSurfaceSettings &surface ) -> TerrainWeights;
    MKT_NODISCARD auto IntersectTerrain( const WorldDescription &world, const eastl::shared_ptr<const asset::Heightmap> &heights, core::float3 origin, core::float3 direction, core::float3 &position ) -> bool;

    /** A generation request owns its immutable settings and eventual image.
     * Readback completes on the render thread. Holding this request in the callback
     * avoids accessing a removed entity or replacing newer editor settings.
     */
    class TerrainNoiseGeneration : public core::RevisionTracked {
    public:
        explicit TerrainNoiseGeneration( const TerrainNoiseSettings &settings );

        auto Fail( const eastl::string &error ) -> void;
        auto Complete( asset::ImageHandle image ) -> void;

        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetSettings() const -> TerrainNoiseSettings;
        MKT_NODISCARD auto GetHeightmap() const -> eastl::shared_ptr<const asset::Heightmap>;

    private:
        eastl::string mError{};
        TerrainNoiseSettings mSettings{};
        eastl::shared_ptr<const asset::Heightmap> mHeightmap{};
    };

}// namespace mikoto::renderer

#endif//MIKOTO_RENDERER_TERRAN_GENERATION_HH
