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


#ifndef MIKOTO_EDITOR_MESH_FRACTURER_HH
#define MIKOTO_EDITOR_MESH_FRACTURER_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/FractureRecipe.hh>

#include <Assets/Fracture.hh>

namespace mikoto::editor {

    /** A mesh to cut, in the space of the actor. */
    struct FractureSource {
        eastl::vector<asset::FractureVertex> mVertices{};
        eastl::vector<core::u32> mIndices{};
        core::u32 mMaterial{}; /**< its slot */
        eastl::string mName{}; /**< of its actor */
    };

    /** A picture with lines to cut along: how bright it is, from the top left. */
    struct FracturePicture {
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<core::u8> mPixels{};
    };

    struct FractureInput {
        eastl::vector<FractureSource> mSources{};
        core::float3 mScale{ 1.0f };               /**< of the actor: the recipe is in metres */
        FractureRecipe mRecipe{};
        eastl::vector<FracturePicture> mPictures{}; /**< by cut; empty where it has none */
    };

    struct FractureOutput {
        asset::Fracture mFracture{};
        bool mWasOpen{};        /**< a mesh has holes: pieces may miss faces */
        core::u32 mFailures{};  /**< cuts that didn't work */
    };

    /**
     * Cuts meshes into pieces with NVIDIA Blast's authoring library, which only the editor contains. Slow for large
     * meshes: call it on a worker. There are no pieces if nothing could be cut: an open surface has no inside.
     */
    MKT_NODISCARD auto FractureMeshes( const FractureInput &input ) -> FractureOutput;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_MESH_FRACTURER_HH
