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

#ifndef MIKOTO_ASSETS_IMPOSTOR_HH
#define MIKOTO_ASSETS_IMPOSTOR_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/Image.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::asset {

    /** How a model is photographed from all around. */
    struct ImpostorDescription {
        core::u32 mGrid{ 16 }; /**< pictures along one side of the atlas */
        core::u32 mViewResolution{ 128 };
        bool mUpperHalfOnly{ true }; /**< for what stands on the ground: nobody sees it from below */
    };

    /** The atlas as the graphics card drew it: RGBA8, larger than it is kept. */
    struct ImpostorPictures {
        ImpostorDescription mDescription{};
        core::u32 mScale{ 1 }; /**< texels drawn for each kept, along one side */

        eastl::vector<core::ubyte> mColor{};   /**< sRGB, coverage */
        eastl::vector<core::ubyte> mSurface{}; /**< normal along the picture's axes, light let through, height */

        // The sphere the pictures fit, in the model's space.
        core::float3 mCenter{};
        core::f32 mRadius{};
        core::f32 mRoughness{ 1.0f };
    };

    /**
     * Pictures of a model from all around, for when it's small on the screen. The renderer mixes the three
     * nearest to the view on a card ( ImpostorModule ); base/Impostor_Helpers.slang says which is where.
     */
    class Impostor final : public core::ReferenceCounted<Impostor> {
    public:
        /** Shrinks and compresses the pictures. Takes a second or two: for a worker. */
        MKT_NODISCARD static auto Cook( const ImpostorPictures &pictures ) -> core::Ref<Impostor>;

        /** The file beside a model that holds its impostor. */
        MKT_NODISCARD static auto GetPath( const filesystem::Path &model ) -> filesystem::Path;
        /** Whether a model has an impostor newer than itself. */
        MKT_NODISCARD static auto IsCurrent( const filesystem::Path &model ) -> bool;
        /** Null without a file, or with one that can't be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &model ) -> core::Ref<Impostor>;
        auto Save( const filesystem::Path &model ) const -> bool;

        auto CreateTextures( renderer::rhi::IGpuDevice &device ) -> void;

        MKT_NODISCARD auto GetDescription() const -> const ImpostorDescription &;
        /** The sphere around the model, in its own space: center, radius. */
        MKT_NODISCARD auto GetSphere() const -> core::float4;
        MKT_NODISCARD auto GetRoughness() const -> core::f32;

        /** Eight bytes per picture: how wide it is in each eighth of its height, from below. */
        MKT_NODISCARD auto GetRows() const -> const eastl::vector<core::u64> &;
        MKT_NODISCARD auto GetColor() const -> const renderer::rhi::TextureHandle &;
        MKT_NODISCARD auto GetSurface() const -> const renderer::rhi::TextureHandle &;
        MKT_NODISCARD auto GetMemoryBytes() const -> core::usize;

        ~Impostor() override = default;

    private:
        ImpostorDescription mDescription{};
        core::float4 mSphere{};
        core::f32 mRoughness{ 1.0f };
        eastl::vector<core::u64> mRows{};

        ImageHandle mColorImage{};
        ImageHandle mSurfaceImage{};
        renderer::rhi::TextureHandle mColor{};
        renderer::rhi::TextureHandle mSurface{};
    };

    using ImpostorHandle = core::Ref<Impostor>;
}

#endif// MIKOTO_ASSETS_IMPOSTOR_HH
