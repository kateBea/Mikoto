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

#ifndef MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MODEL_HH
#define MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MODEL_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/FaceShadowMap.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/AnimeSurface.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** What the painter needs to know about a material of the character. */
    struct FaceShadowSurface {
        material::AnimeSettings mSettings{};
        core::float3 mColor{ 1.0f };
        bool mIsDoubleSided{};
        core::f32 mAlphaCutoff{}; /**< 0 where nothing is cut out */

        // The color texture, for the screen; without pixels the color alone counts.
        filesystem::Path mPicture{};
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<glm::u8vec4> mPixels{};
    };

    /**
     * A character as it was modeled, before any joint moves it, measured from its head: the face's middle is the origin, half its
     * width is 1, X points to the character's left, Y up and Z where it looks.
     */
    struct FaceShadowModel {
        /** The triangles of one surface. */
        struct Part {
            core::u32 mFirstIndex{};
            core::u32 mIndexCount{};
            core::u32 mSurface{};
        };

        eastl::vector<core::float3> mPlaces{};
        eastl::vector<core::float3> mNormals{};
        eastl::vector<core::float2> mColorUvs{};
        eastl::vector<core::float2> mMapUvs{}; /**< where a face shadow map is read, for the face alone */
        eastl::vector<core::u32> mIndices{};

        eastl::vector<Part> mParts{}; /**< the face comes first */
        eastl::vector<FaceShadowSurface> mSurfaces{};

        core::f32 mRadius{ 1.0f }; /**< half of the face's width in metres */
    };

    /** The character that @p face belongs to: every mesh of the same model under the same root. Empty without a mesh. */
    MKT_NODISCARD auto CollectFaceShadowModel( scene::World &world, scene::Actor &face ) -> eastl::optional<FaceShadowModel>;

    /** Reads the color textures; from any thread. What can't be read is left out. */
    auto LoadFaceShadowPictures( FaceShadowModel &model ) -> void;

    /** Finds out what each texel of the face's texture shows. */
    MKT_NODISCARD auto BakeFaceTexels( const FaceShadowModel &model, core::u32 size ) -> FaceTexels;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_MODEL_HH
