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

#include <EASTL/algorithm.h>

#include <Application/EditorState.hh>
#include <Application/PreviewImage.hh>
#include <Application/ShaderPictures.hh>

#include <Core/Profiler.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Graphics/Core/RenderSystem.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using graphics::UserShaderHandle;

    static constexpr cstr kPictureFolder{ "ShaderPictures" };
    static constexpr cstr kPictureExtension{ ".png" };
    static constexpr u32 kPictureHeight{ 144 };

    // What moves has come somewhere by then: two seconds of the shader's own time.
    static constexpr u32 kFramesBefore{ 20 };
    static constexpr f32 kSecondsPerFrame{ 0.1f };

    // The file is there a few frames after it was asked for.
    static constexpr u32 kFramesToWait{ 30 };

    // Afterwards the preview's renderer is let go of.
    static constexpr u32 kIdleFramesToKeep{ 120 };

    static auto GetKey( const filesystem::Path &shader ) -> eastl::string {
        return shader.GetC_Str();
    }

    // The oldest there is for a file that doesn't exist.
    static auto GetSaveTime( const std::filesystem::path &file ) -> std::filesystem::file_time_type {
        std::error_code error{};
        const auto time{ std::filesystem::last_write_time( file, error ) };
        return error ? std::filesystem::file_time_type::min() : time;
    }

    // Whether the picture was taken after every file of the shader was last saved.
    static auto IsCurrent( const filesystem::Path &picture, const shaders::ShaderReflection &reflection ) -> bool {
        const auto taken{ GetSaveTime( picture.GetPathTyped<std::filesystem::path>() ) };

        return eastl::all_of( reflection.mDependencies.begin(), reflection.mDependencies.end(), [taken]( const eastl::string &file ) {
            return GetSaveTime( filesystem::Path{ file.c_str() }.GetPathTyped<std::filesystem::path>() ) <= taken;
        } );
    }

    ShaderPictures::ShaderPictures( rhi::IGpuDevice *device, EditorState &state )
        : mDevice{ device },
          mState{ &state } {
    }

    ShaderPictures::~ShaderPictures() = default;

    auto ShaderPictures::Request( const ShaderFile &file ) -> void {
        auto key{ GetKey( file.mPath ) };

        if ( const auto known{ mPictures.find( key ) }; known != mPictures.end() ) {
            known->second.mDrawsMesh = file.mDrawsMesh;
        }
        else {
            const auto picture{ filesystem::CacheDirectories::GetEntry( filesystem::CacheKind::eThumbnails, file.mPath, kPictureExtension, kPictureFolder ) };
            const bool isShown{ GetSaveTime( picture.GetPathTyped<std::filesystem::path>() ) >= file.mSaved };

            // The one of an earlier session shows until the compiler has told whether it still holds.
            mPictures.emplace( key, Picture{
                .mTexture = isShown ? LoadPreviewTexture( mDevice, picture, "Shader picture" ) : rhi::TextureHandle{},
                .mFile = picture,
                .mDrawsMesh = file.mDrawsMesh,
            } );
        }

        // A part of other files has no picture of its own, unless somebody opened it.
        const auto known{ graphics::RenderSystem::Get().GetUserShaders()->GetShaders() };
        const bool isOpen{ eastl::any_of( known.begin(), known.end(), [&file]( const UserShaderHandle &shader ) { return shader->GetPath() == file.mPath; } ) };

        if ( !file.mIsPart || isOpen ) {
            mRequested.push_back( eastl::move( key ) );
        }
    }

    auto ShaderPictures::Update() -> void {
        MKT_BEGIN_PROFILER();

        if ( mShot ) {
            mIdleFrames = 0;
            Take();
        }
        else if ( Begin() ) {
            mIdleFrames = 0;
        }
        else if ( ++mIdleFrames == kIdleFramesToKeep ) {
            mPreview.reset();
        }

        mRequested.clear();
    }

    auto ShaderPictures::Begin() -> bool {
        for ( const auto &key: mRequested ) {
            auto &picture{ mPictures[key] };

            if ( !picture.mShader ) {
                picture.mShader = graphics::RenderSystem::Get().GetUserShaders()->Load( filesystem::Path{ key.c_str() } );
            }

            const auto &shader{ picture.mShader };

            // One after the other: the compiler has enough to do with one.
            if ( shader->IsCompiling() ) {
                return true;
            }

            if ( shader->GetRevision() == picture.mRevision ) {
                continue;
            }

            if ( picture.mRevision == 0 && picture.mTexture && IsCurrent( picture.mFile, shader->GetReflection() ) ) {
                picture.mRevision = shader->GetRevision();
                continue;
            }

            Shot shot{
                .mKey = key,
                .mRevision = shader->GetRevision(),
            };
            shot.mValues.mShader = shader->GetPath();
            shot.mSettings.mDrawsMesh = picture.mDrawsMesh;

            if ( !ChooseShaderPreview( shader->GetReflection(), shot.mSettings, shot.mValues.mEffect ) ) {
                picture.mRevision = shot.mRevision;
                picture.mTexture = {};
                continue;
            }

            mShot = eastl::move( shot );
            return true;
        }

        return false;
    }

    auto ShaderPictures::Take() -> void {
        auto &shot{ *mShot };
        const auto &picture{ mPictures[shot.mKey] };
        const auto file{ picture.mFile.GetPathTyped<std::filesystem::path>() };

        // Saved meanwhile: its next version gets the picture.
        if ( picture.mShader->GetRevision() != shot.mRevision ) {
            mShot.reset();
            return;
        }

        if ( !mPreview ) {
            mPreview = eastl::make_unique<ShaderPreview>( mDevice, *mState, graphics::SceneRendererFlagsBits::EnableCaptures );
        }

        ( void )mPreview->RenderShader( picture.mShader, shot.mValues, shot.mSettings, kSecondsPerFrame, ShaderPreview::kSize );

        // Nothing is drawn while the driver still works on it.
        if ( !shot.mIsRequested && ( mPreview->IsPreparing() || picture.mShader->IsPreparing() ) ) {
            return;
        }

        ++shot.mFrames;

        if ( shot.mIsRequested && GetSaveTime( file ) != shot.mSavedBefore ) {
            Finish( LoadPreviewTexture( mDevice, picture.mFile, "Shader picture" ) );
        }
        else if ( shot.mFrames >= ( shot.mIsRequested ? kFramesToWait : kFramesBefore ) ) {
            // Without a picture, when the preview has none to show or the file never came.
            if ( shot.mIsRequested || !mPreview->GetProblem().empty() ) {
                Finish( {} );
                return;
            }

            std::error_code error{};
            std::filesystem::create_directories( file.parent_path(), error );
            shot.mSavedBefore = GetSaveTime( file );
            shot.mIsRequested = mPreview->SavePicture( picture.mFile, kPictureHeight );
            shot.mFrames = 0;
        }
    }

    auto ShaderPictures::Finish( rhi::TextureHandle texture ) -> void {
        auto &picture{ mPictures[mShot->mKey] };
        picture.mTexture = eastl::move( texture );
        picture.mRevision = mShot->mRevision;
        mShot.reset();
    }

    auto ShaderPictures::GetPicture( const filesystem::Path &shader ) const -> rhi::TextureHandle {
        const auto found{ mPictures.find( GetKey( shader ) ) };
        return found != mPictures.end() ? found->second.mTexture : rhi::TextureHandle{};
    }

    auto ShaderPictures::GetShader( const filesystem::Path &shader ) const -> UserShaderHandle {
        const auto found{ mPictures.find( GetKey( shader ) ) };
        return found != mPictures.end() ? found->second.mShader : UserShaderHandle{};
    }
}// namespace mikoto::editor
