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


// A shader file of a project: compiled in the background, again whenever the file or something it includes is
// saved. A mistake is reported and the last version that worked keeps running.

#ifndef MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_HH
#define MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_HH

#include <future>

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Types.hh>

#include <Shaders/ShaderReflection.hh>

namespace mikoto::renderer {

    /** How something drawn mixes with the picture. */
    enum class UserBlend : core::u8 {
        eOpaque,
        eAlpha,    /**< by the color's alpha */
        eAdditive, /**< adds light, by the color's alpha */
    };

    /** How something is drawn: each difference is a pipeline of its own. */
    struct UserDrawState {
        UserBlend mBlend{ UserBlend::eOpaque };
        rhi::PrimitiveTopology mTopology{ rhi::PrimitiveTopology::eTriangleList };

        // Against the depth buffer, where there is one.
        bool mHasDepth{ true };
        bool mDepthTest{ true };
        bool mDepthWrite{ true };

        bool mTwoSided{ true };
        rhi::Format mColorFormat{ rhi::Format::eRGBA16_FLOAT };

        MKT_NODISCARD auto operator==( const UserDrawState & ) const -> bool = default;
    };

    /** The stages of a project's shader that draw: its own, and one for each screen effect. */
    MKT_NODISCARD auto GetUserDrawStages( const filesystem::Path &path, const shaders::ShaderReflection &reflection ) -> eastl::vector<ShaderStageRequest>;

    /** Where a shader's compilation stands. */
    enum class UserShaderState : core::u8 {
        eCompiling, /**< for the first time: there is nothing to run yet */
        eReady,
        eFailed,    /**< the newest text doesn't compile; what worked before still runs */
    };

    /** One shader file. Everything is called on the engine's thread; the compiler works on others. */
    class UserShader final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit UserShader( const filesystem::Path &path );

        /** Compiles the file again. */
        auto Rebuild() -> void;

        /** Takes over what the compiler finished. */
        auto Update() -> void;

        /** Until the first version is there, or has failed. */
        auto Wait() -> void;

        /** Compiles again when a file it was made from is newer. */
        auto RebuildWhenChanged() -> void;

        MKT_NODISCARD auto GetState() const -> UserShaderState;
        MKT_NODISCARD auto IsCompiling() const -> bool { return mBuild.valid(); }

        /** What the compiler says about the newest text; empty when it compiled. */
        MKT_NODISCARD auto GetError() const -> const eastl::string & { return mError; }

        /** Changes with every version that takes over. */
        MKT_NODISCARD auto GetRevision() const -> core::u32 { return mRevision; }

        MKT_NODISCARD auto GetPath() const -> const filesystem::Path & { return mPath; }

        /** What the version that runs declares; empty before there is one. */
        MKT_NODISCARD auto GetReflection() const -> const shaders::ShaderReflection &;

        // Pipelines of the version that runs. Empty while the driver still makes one, and where the shader has no such
        // entry point.

        MKT_NODISCARD auto GetComputePipeline( eastl::string_view entryPoint ) -> rhi::PipelineHandle;
        MKT_NODISCARD auto GetDrawPipeline( const UserDrawState &state ) -> rhi::PipelineHandle;
        MKT_NODISCARD auto GetEffectPipeline( eastl::string_view effect, rhi::Format format ) -> rhi::PipelineHandle;

        ~UserShader();

    private:
        // [Internal types]
        struct Version;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Build( const filesystem::Path &path ) -> eastl::shared_ptr<Version>;

    private:
        filesystem::Path mPath{};
        eastl::string mError{};
        core::u32 mRevision{};

        eastl::shared_ptr<Version> mVersion{};
        std::future<eastl::shared_ptr<Version>> mBuild{};
        bool mChangedWhileBuilding{};

        // The files of the newest text, whether it compiled or not, and when they were last saved.
        eastl::vector<eastl::string> mFiles{};
        core::i64 mSaved{};
    };

    using UserShaderHandle = eastl::shared_ptr<UserShader>;

    /** The project's shaders that something uses, one for each file. */
    class UserShaderLibrary final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** Once a frame. */
        auto Update() -> void;

        /** Lets go of every shader, after its compilation; those still held elsewhere stay as they are. */
        auto Clear() -> void;

        /** The shader of a file; the first request starts compiling it. */
        MKT_NODISCARD auto Load( const filesystem::Path &path ) -> UserShaderHandle;

        MKT_NODISCARD auto GetShaders() const -> eastl::span<const UserShaderHandle> { return mShaders; }

    private:
        eastl::vector<UserShaderHandle> mShaders{};
        core::f64 mLastCheck{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_HH
