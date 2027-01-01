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


// What a world's scripts asked the GPU Device to do: dispatches and copies in the order they were called,
// draws of the last update, and passes that join every view. Nothing here touches the GPU Device; the world's
// graph replays the calls, and each view's graph draws ( UserShaderModule ).

#ifndef MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_WORLD_HH
#define MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_WORLD_HH

#include <EASTL/functional.h>
#include <EASTL/hash_set.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/WorldRenderExtension.hh>
#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>

namespace mikoto::renderer {

    class WorldRenderState;

    /** The samplers that every shader can ask for ( Sampling in Mikoto.slang ). */
    struct UserSamplers {
        FGSamplerHandle mLinearWrap{};
        FGSamplerHandle mLinearClamp{};
        FGSamplerHandle mPointWrap{};
        FGSamplerHandle mPointClamp{};

        MKT_NODISCARD static auto Create( FrameGraph &graph ) -> UserSamplers;

        /** Writes their numbers into a frame record. */
        auto Fill( PassContext &context, UserShaderFrame &frame ) const -> void;
    };

    /** The parameters of one call: where they are in the memory of its list. */
    struct UserCallParameters {
        core::usize mFirstByte{};
        core::usize mByteCount{};
        core::u32 mFirstUse{};
        core::u32 mUseCount{};
    };

    /** What each call's parameters and data are kept in, so that a call allocates nothing of its own. */
    struct UserCallMemory {
        eastl::vector<core::ubyte> mBytes{};
        eastl::vector<UserResourceUse> mUses{};

        auto Clear() -> void;

        /** @returns What is wrong with the parameters; empty when they were added. */
        MKT_NODISCARD auto Pack( const UserShaderParameters &values, const shaders::ShaderParameterLayout &layout, UserCallParameters &parameters ) -> eastl::string;

        /** Copies what a call of another list has. */
        MKT_NODISCARD auto Take( const UserCallMemory &other, const UserCallParameters &parameters ) -> UserCallParameters;
        MKT_NODISCARD auto TakeBytes( eastl::span<const core::ubyte> bytes ) -> core::usize;

        MKT_NODISCARD auto GetUses( const UserCallParameters &parameters ) const -> eastl::span<const UserResourceUse>;
    };

    /** A buffer on its way back from the GPU Device. */
    struct UserReadback {
        rhi::BufferHandle mBuffer{};
        core::usize mSize{};
        core::u64 mRecordedFrame{}; /**< 0 until its copy was recorded */
        eastl::vector<core::ubyte> mBytes{}; /**< instead of the buffer, where the processor has the contents anyway */

        /** Whether the copy is finished; a few frames after it was asked for. */
        MKT_NODISCARD auto IsReady() const -> bool;

        /** The bytes. Only when ready. */
        MKT_NODISCARD auto Read() const -> eastl::vector<core::ubyte>;
    };

    /** One thing a script asked for outside a view, in the order of the calls. */
    struct UserCall {
        enum class Kind : core::u8 {
            eDispatch,
            eDispatchIndirect,
            eWrite,
            eReadBack,
        };

        Kind mKind{ Kind::eDispatch };

        // Dispatches. The pipeline is the one the parameters were made for, whatever is saved meanwhile.
        rhi::PipelineHandle mPipeline{};
        core::uint3 mGroups{ 1 };
        UserCallParameters mParameters{};

        /** The first with its entry point: it may prepare something, so it is never left out. */
        bool mIsFirst{};

        /** The group counts, what is written, or what is read back. */
        eastl::shared_ptr<UserBuffer> mBuffer{};
        core::u32 mOffset{};

        // The bytes a write brings.
        core::usize mFirstByte{};
        core::usize mByteCount{};

        eastl::shared_ptr<UserReadback> mReadback{};
    };

    /** Something drawn with a project's vertex and pixel shader. */
    struct UserDraw {
        UserShaderHandle mShader{};
        core::u32 mShaderRevision{}; /**< the version that the parameters were made for */
        UserDrawState mState{};
        UserCallParameters mParameters{};

        core::u32 mVertexCount{};
        core::u32 mInstanceCount{ 1 };

        /** Vertex and instance counts written by a shader, instead of the two above. */
        eastl::shared_ptr<UserBuffer> mArguments{};
        core::u32 mArgumentsOffset{};

        eastl::shared_ptr<UserMesh> mMesh{};
        core::float4x4 mTransform{ 1.0f };

        /** A box around all of it in the world; views that don't see it skip the draw. No size: always drawn. */
        core::float3 mCenter{};
        core::float3 mExtent{};

        /** Whether a camera sees it, and its shader is still the one that it was made for. */
        MKT_NODISCARD auto IsShown( const core::float4x4 &viewProjection ) const -> bool;
    };

    /** Where in a view's frame a pass runs. */
    enum class UserPassStage : core::u8 {
        eBeforeLighting,    /**< depth and normals exist, the picture doesn't yet */
        eAfterTransparency, /**< the lit scene, in light before tone mapping */
        eAfterDepthOfField, /**< the same, after lens blur and temporal anti-aliasing */
        eAfterToneMapping,  /**< display colors, below the interface */
        eCount,
    };

    /** A texture that a pass uses only within a frame. */
    struct UserPassTexture {
        eastl::string mName{};
        core::uint2 mSize{};          /**< in pixels; zero follows the view */
        core::float2 mViewScale{ 1 }; /**< of the view's size */
        rhi::Format mFormat{ rhi::Format::eRGBA16_FLOAT };

        MKT_NODISCARD auto GetSize( core::uint2 view ) const -> core::uint2;
    };

    /** A buffer that a pass uses only within a frame. */
    struct UserPassBuffer {
        eastl::string mName{};
        core::u32 mCount{};
        core::u32 mStride{};
    };

    /** How a task touches a resource. */
    enum class UserPassAccess : core::u8 {
        eRead,   /**< a buffer or texture its shaders read */
        eWrite,  /**< a buffer or texture its shaders write */
        eTarget, /**< the texture it draws into */
        eDepth,  /**< the depth buffer it draws against */
    };

    /** A use a task declares; the graph makes the barriers and the order from these. */
    struct UserPassUse {
        UserPassAccess mAccess{ UserPassAccess::eRead };

        // One of these.
        UserPassResource mResource{};
        eastl::shared_ptr<UserBuffer> mBuffer{};
        eastl::shared_ptr<UserTexture> mTexture{};
    };

    /** One command of a task, recorded anew each update. */
    struct UserPassCommand {
        enum class Kind : core::u8 {
            eDispatch,
            eDispatchPixels, /**< a thread for each pixel of mPixels */
            eDraw,
        };

        Kind mKind{ Kind::eDispatch };

        // Dispatches.
        rhi::PipelineHandle mPipeline{};
        core::uint3 mGroups{ 1 };
        core::uint3 mGroupSize{ 1 };
        UserPassResource mPixels{};

        // Draws. Without a depth or color format: those of the task's targets.
        UserShaderHandle mShader{};
        core::u32 mShaderRevision{};
        UserDrawState mState{};
        core::u32 mVertexCount{};
        core::u32 mInstanceCount{ 1 };

        UserCallParameters mParameters{};
    };

    /** A step of a pass: a compute or a drawing task of the view's frame graph. */
    struct UserPassTask {
        eastl::string mName{};
        bool mDraws{};
        eastl::vector<UserPassUse> mUses{};

        eastl::vector<UserPassCommand> mCommands{};
        UserCallMemory mMemory{};
    };

    /**
     * A project's own pass: textures, buffers and tasks with declared uses, registered once. Every view of the world
     * builds them into its frame graph; the tasks' commands come new with each update.
     */
    struct UserPass {
        eastl::string mName{};
        UserPassStage mStage{ UserPassStage::eAfterTransparency };

        eastl::vector<UserPassTexture> mTextures{};
        eastl::vector<UserPassBuffer> mBuffers{};
        eastl::vector<UserPassTask> mTasks{};

        /** Whether one of its tasks traces rays: the scene is only built for tracing when something does. */
        MKT_NODISCARD auto UsesScene() const -> bool;
    };

    /** What keeps a pass from being built into a view's graph; empty when nothing does. */
    MKT_NODISCARD auto CheckPass( const UserPass &pass ) -> eastl::string;

    /** The world's calls, draws and passes. */
    class UserShaderWorld final : public IWorldRenderExtension {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Project shaders" };

        /** Names the extension by its address. */
        static constexpr char kExtensionKey{};

        explicit UserShaderWorld( WorldRenderState &state );

        // For scripts.

        /** Before the scripts of an update: what they draw replaces what the last update drew. */
        auto BeginUpdate( core::f64 time, core::f32 delta ) -> void;

        /** Forgets everything: the scripts are gone. */
        auto Clear() -> void;

        /** The parameters are in GetCallMemory(). */
        auto Call( UserCall call ) -> void;

        /** The parameters are in GetDrawMemory(). */
        auto Draw( UserDraw draw ) -> void;

        MKT_NODISCARD auto GetCallMemory() -> UserCallMemory & { return mMemory; }
        MKT_NODISCARD auto GetDrawMemory() -> UserCallMemory & { return mDrawMemory; }

        auto AddPass( eastl::shared_ptr<UserPass> pass ) -> void;
        auto RemovePass( const UserPass &pass ) -> void;

        // For the renderer.

        /** Adds its work to the world's graph once there is some. */
        auto PrepareWorldGraph() -> void;

        /** Another number whenever the passes change, never one that another world had. */
        MKT_NODISCARD auto GetPassRevision() const -> core::u64 { return mPassRevision; }
        MKT_NODISCARD auto GetPasses() const -> eastl::span<const eastl::shared_ptr<UserPass>> { return mPasses; }

        /** Whether something was ever drawn: views then keep a pass for it. */
        MKT_NODISCARD auto HasDrawn() const -> bool { return mHasDrawn; }
        MKT_NODISCARD auto GetDraws() const -> eastl::span<const UserDraw> { return mDraws; }
        MKT_NODISCARD auto GetDrawMemory() const -> const UserCallMemory & { return mDrawMemory; }

        MKT_NODISCARD auto GetTime() const -> core::f64 { return mTime; }
        MKT_NODISCARD auto GetDeltaTime() const -> core::f32 { return mDeltaTime; }

    private:
        // [Internal types]
        struct GraphInfo {
            FGBufferHandle mParameters{};
            UserSamplers mSamplers{};
        };

        // A resource the recorded calls use, in this frame's graph.
        struct Import {
            const void *mResource{};
            FGBufferHandle mBuffer{};
            FGTextureHandle mTexture{};
            bool mIsWritten{};// by one of the calls

            // Since the last barrier.
            bool mWasRead{};
            bool mWasWritten{};
            bool mIsSampled{};
        };

    private:
        // [Internal usage]

        // More frames than the GPU Device should catch up with at once: a view that was hidden or still compiling. Data
        // that scripts wrote, and the first dispatch of each kind ( it may prepare something ), are kept.
        auto DropOldUpdates() -> void;

        auto RegisterWorldGraph( FrameGraph &graph ) -> void;
        auto Prepare( FGResourcePreparationContext &context ) -> void;
        auto ImportResources( FGNodeBuilder &builder ) -> void;
        auto Upload( TransferContext &context ) -> void;
        auto Replay( ComputeContext &context ) -> void;

        // Waits for earlier writes and changes textures as the uses need.
        auto PrepareUses( ComputeContext &context, eastl::span<const UserResourceUse> uses ) -> void;
        auto AddImport( FGNodeBuilder &builder, const eastl::shared_ptr<UserBuffer> &buffer, const eastl::shared_ptr<UserTexture> &texture, bool writes ) -> void;
        MKT_NODISCARD auto FindImport( const void *resource ) -> Import *;

    private:
        WorldRenderState &mState;
        GraphInfo mInfo{};

        core::f64 mTime{};
        core::f32 mDeltaTime{};

        // Calls since the graph last ran, and where each update's begin.
        eastl::vector<UserCall> mCalls{};
        UserCallMemory mMemory{};
        eastl::vector<core::usize> mUpdates{};
        eastl::hash_set<const rhi::IPipeline *> mKnownPipelines{};

        // What the graph records now.
        eastl::vector<UserCall> mRecordedCalls{};
        UserCallMemory mRecordedMemory{};
        eastl::vector<Import> mImports{};
        bool mWasReplayed{ true };

        eastl::vector<UserDraw> mDraws{};
        UserCallMemory mDrawMemory{};
        bool mHasDrawn{};

        eastl::vector<eastl::shared_ptr<UserPass>> mPasses{};
        core::u64 mPassRevision{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_WORLD_HH
