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

#ifndef MIKOTO_APPLICATION_SHADER_PICTURES_HH
#define MIKOTO_APPLICATION_SHADER_PICTURES_HH

#include <filesystem>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Application/ShaderFiles.hh>
#include <Application/ShaderPreview.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Rhi/GpuDevice.hh>

namespace mikoto::editor {
    struct EditorState;

    /**
     * A small picture of what each shader of the project shows. It is taken once for every version of a shader and kept
     * in the project's cache. One shader after the other is compiled and runs for a moment, so a long list costs hardly
     * more than a single preview.
     */
    class ShaderPictures final {
    public:
        ShaderPictures( rhi::IGpuDevice *device, EditorState &state );

        /** Asks for the picture of a file that is on the screen; once a frame, for as long as it is. */
        auto Request( const ShaderFile &file ) -> void;

        /** Goes on with what was asked for since the last call; once a frame. */
        auto Update() -> void;

        /** Empty until there is one, and for a shader that shows nothing. */
        MKT_NODISCARD auto GetPicture( const filesystem::Path &shader ) const -> rhi::TextureHandle;

        /** Empty until the shader's turn to be compiled has come. */
        MKT_NODISCARD auto GetShader( const filesystem::Path &shader ) const -> graphics::UserShaderHandle;

        ~ShaderPictures();

    private:
        // [Internal types]

        struct Picture {
            graphics::UserShaderHandle mShader{};
            rhi::TextureHandle mTexture{};
            filesystem::Path mFile{};
            bool mDrawsMesh{};

            // The version the picture shows, or for which there is none to take.
            core::u32 mRevision{};
        };

        // The picture that is being taken.
        struct Shot {
            eastl::string mKey{};
            core::u32 mRevision{};
            core::u32 mFrames{};
            bool mIsRequested{};
            std::filesystem::file_time_type mSavedBefore{};

            material::ScreenEffectSettings mValues{};
            ShaderPreviewSettings mSettings{};
        };

    private:
        // [Internal usage]

        // Finds something to do in what was asked for. Returns whether there was anything.
        auto Begin() -> bool;
        auto Take() -> void;
        auto Finish( rhi::TextureHandle texture ) -> void;

    private:
        rhi::IGpuDevice *mDevice{};
        EditorState *mState{};

        eastl::unordered_map<eastl::string, Picture> mPictures{};
        eastl::vector<eastl::string> mRequested{};

        eastl::optional<Shot> mShot{};
        eastl::unique_ptr<ShaderPreview> mPreview{};
        core::u32 mIdleFrames{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SHADER_PICTURES_HH
