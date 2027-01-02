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

#ifndef MIKOTO_GRAPHICS_USER_SHADER_WORLD_HH
#define MIKOTO_GRAPHICS_USER_SHADER_WORLD_HH

#include <future>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/hash_map.h>
#include <EASTL/hash_set.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/variant.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/WorldRenderGraph.hh>

#include <Rhi/Descriptor.hh>
#include <Rhi/Pipeline.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <Shaders/ShaderReflection.hh>

// How a project's shaders get their data on GPU Devices without descriptor tables and addresses ( Direct3D 11, OpenGL ):
// UserShaderSlots.slang.

// A shader file of a project: compiled in the background, again whenever the file or something it includes is
// saved. A mistake is reported and the last version that worked keeps running.

// What a project's own shaders work with: buffers and textures that live as long as a script keeps them, and
// the values of a shader's parameters by name.

// What a world's scripts asked the GPU Device to do: dispatches and copies in the order they were called,
// draws of the last update, and passes that join every view. Nothing here touches the GPU Device; the world's
// graph replays the calls, and each view's graph draws ( UserShaderModule ).

namespace mikoto::graphics {

    class WorldRenderState;

    // =================================================
    // Slots
    // =================================================

    /** What one draw or effect gets; MktSlotCall in the shader. */
    struct UserSlotCall {
        core::float4x4 mTransform{ 1.0f };

        // The camera.
        core::float4x4 mView{ 1.0f };
        core::float4x4 mProjection{ 1.0f };
        core::float4x4 mInverseProjection{ 1.0f };
        core::float4x4 mInverseViewProjection{ 1.0f };
        core::float4 mViewPosition{};

        core::f32 mTime{};
        core::f32 mDeltaTime{};
        core::u32 mFrameIndex{};
        core::f32 mWeight{ 1.0f };
        core::uint2 mViewSize{};
        core::u32 mHasDepth{};

        // Where things begin among the words, in steps of four words.
        core::u32 mParameters{};
        core::u32 mVertices{};
        core::u32 mIndices{};

        core::f32 mExposure{ 1.0f };
        core::u32 mPadding{};
    };

    MKT_STATIC_ASSERT( sizeof( UserSlotCall ) == 384, "Must match MktSlotCall." );

    inline constexpr core::u32 kUserCallSlot{};
    inline constexpr core::u32 kUserSamplerSlot{ 1 };
    inline constexpr core::u32 kUserFirstTextureSlot{ 2 };
    inline constexpr core::u32 kUserTextureSlots{ 8 };
    inline constexpr core::u32 kUserWordSlot{ 10 }; /**< every buffer and all parameters of a frame, as a texture of whole numbers */

    // Of the textures: what an effect works on. A draw may use these, too.
    inline constexpr core::u32 kUserPictureTexture{};
    inline constexpr core::u32 kUserDepthTexture{ 1 };
    inline constexpr core::u32 kUserFirstOwnTexture{ 2 };

    /** Texels in a row of the words' texture, four words each. */
    inline constexpr core::u32 kUserWordColumns{ 1024 };

    MKT_NODISCARD auto GetUserSlotBindings() -> eastl::span<const rhi::BindingLayoutItem>;

    // =================================================
    // A shader
    // =================================================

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

        /** While the driver still makes a pipeline that somebody asked for. */
        MKT_NODISCARD auto IsPreparing() const -> bool;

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

    // =================================================
    // Its resources
    // =================================================

    /** What a resource parameter holds without a resource ( kMktNoTexture ). */
    inline constexpr core::u32 kNoUserResource{ ~core::u32{} };

    /** What every call can ask about the frame; MktFrame in Mikoto.slang. */
    struct UserShaderFrame {
        core::u64 mCamera{};
        core::f32 mTime{};
        core::f32 mDeltaTime{};
        core::u32 mFrameIndex{};
        core::u32 mDepth{ kNoUserResource };
        core::u32 mNormals{ kNoUserResource };
        core::u32 mMotion{ kNoUserResource };
        core::uint2 mViewSize{};
        core::u32 mLinearWrap{};
        core::u32 mLinearClamp{};
        core::u32 mPointWrap{};
        core::u32 mPointClamp{};
    };

    /** What one call gets; MktCall in Mikoto.slang. */
    struct UserShaderCall {
        core::u64 mParameters{};
        core::u64 mFrame{};
        core::u64 mVertices{};
        core::u64 mIndices{};
        core::float4x4 mTransform{ 1.0f };
        core::u32 mColor{ kNoUserResource };
        core::f32 mWeight{ 1.0f };
    };

    MKT_STATIC_ASSERT( sizeof( UserShaderFrame ) == 56, "Must match MktFrame." );
    MKT_STATIC_ASSERT( sizeof( UserShaderCall ) == 104, "Must match MktCall." );
    MKT_STATIC_ASSERT( sizeof( UserShaderCall ) <= rhi::kMaxPushConstantSize, "Calls travel as push constants." );

    /** One corner of a mesh; MeshVertex in Mikoto.slang. */
    struct UserMeshVertex {
        core::float3 mPosition{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
        core::float2 mUv{};
    };

    /** Memory on the GPU Device that shaders read and write. Starts as zeros. */
    struct UserBuffer {
        eastl::string mName{};
        core::u32 mCount{};
        core::u32 mStride{};
        eastl::shared_ptr<FGSharedBufferStorage> mStorage{};

        /** Instead of the storage where shaders can't write: every view brings these along ( UserSlots.hh ). */
        eastl::vector<core::ubyte> mBytes{};

        MKT_NODISCARD auto GetSizeBytes() const -> core::usize { return core::usize{ mCount } * mStride; }
    };

    /** A picture that shaders read and write, and draws can go into. Starts black and transparent. */
    struct UserTexture {
        eastl::string mName{};
        core::uint2 mSize{};
        rhi::Format mFormat{ rhi::Format::eRGBA16_FLOAT };
        eastl::shared_ptr<FGSharedTextureStorage> mStorage{};
    };

    /** A mesh as one corner after another, for DrawMesh. */
    struct UserMesh {
        core::u32 mIndexCount{};
        core::float3 mCenter{};
        core::f32 mRadius{};
        eastl::shared_ptr<UserBuffer> mVertices{};
        eastl::shared_ptr<UserBuffer> mIndices{};
    };

    /** Whether shaders find resources by number ( Vulkan, Direct3D 12 ). Elsewhere they get them through a few slots, can't write, and only draw. */
    MKT_NODISCARD auto HasUserTables() -> bool;

    /** Throws when the device refuses. Indirect arguments can come out of every buffer. */
    MKT_NODISCARD auto CreateUserBuffer( core::u32 count, core::u32 stride, eastl::string_view name, eastl::span<const core::ubyte> contents = {} ) -> eastl::shared_ptr<UserBuffer>;
    MKT_NODISCARD auto CreateUserTexture( core::uint2 size, rhi::Format format, eastl::string_view name ) -> eastl::shared_ptr<UserTexture>;

    /** Something a pass of a view names before it exists ( UserPass ). */
    struct UserPassResource {
        enum class Kind : core::u8 {
            eColor,   /**< the view's picture so far */
            eDepth,   /**< the depth buffer */
            eNormals, /**< the directions surfaces face */
            eMotion,  /**< how far surfaces moved; only with temporal anti-aliasing */
            eScene,   /**< what rays meet */
            eTexture, /**< one the pass declared */
            eBuffer,  /**< one the pass declared */
        };

        Kind mKind{ Kind::eColor };
        core::u32 mIndex{};

        MKT_NODISCARD auto operator==( const UserPassResource & ) const -> bool = default;
    };

    /** A resource that a call's parameters name. */
    struct UserResourceUse {
        eastl::shared_ptr<UserBuffer> mBuffer{};
        eastl::shared_ptr<UserTexture> mTexture{};

        /** An image of the project, where it gets a slot when the view draws. */
        rhi::TextureHandle mImage{};

        // Known only while the pass records: the number goes into the parameters then.
        eastl::optional<UserPassResource> mPassResource{};
        core::u32 mOffset{}; /**< of the number, from the first byte of the call's parameters */

        bool mWrites{};
    };

    /**
     * The values of a shader's parameters, by name. They stay when the shader is compiled again, and a name
     * that the shader no longer has is simply not used.
     */
    class UserShaderParameters final {
    public:
        auto Clear() -> void;

        /** One to four numbers. They become whole numbers where the shader wants them. */
        auto SetNumbers( eastl::string_view name, eastl::span<const core::f64> values ) -> void;
        auto SetMatrix( eastl::string_view name, const core::float4x4 &value ) -> void;
        auto SetBuffer( eastl::string_view name, eastl::shared_ptr<UserBuffer> value ) -> void;
        auto SetTexture( eastl::string_view name, eastl::shared_ptr<UserTexture> value ) -> void;

        /** A texture of the project; it is only read. */
        auto SetTexture( eastl::string_view name, rhi::TextureHandle value ) -> void;
        auto SetPassResource( eastl::string_view name, UserPassResource value ) -> void;

        /**
         * Adds the bytes the shader reads to @p bytes, aligned, and the resources to @p uses. Numbers nobody
         * set have the value the shader gives them.
         *
         * @returns What is wrong, for the person who wrote the script; empty when all is well. Nothing was added then.
         */
        MKT_NODISCARD auto Pack( const shaders::ShaderParameterLayout &layout, eastl::vector<core::ubyte> &bytes, eastl::vector<UserResourceUse> &uses ) const
            -> eastl::string;

        /** Bytes between the parameters of two calls. */
        static constexpr core::usize kAlignment{ 16 };

    private:
        // [Internal types]
        struct Numbers {
            eastl::array<core::f64, 4> mValues{};
            core::u32 mCount{};
        };

        using Value = eastl::variant<Numbers, core::float4x4, eastl::shared_ptr<UserBuffer>, eastl::shared_ptr<UserTexture>, rhi::TextureHandle, UserPassResource>;

    private:
        // [Internal usage]
        auto Set( eastl::string_view name, Value value ) -> void;

    private:
        eastl::hash_map<eastl::string, Value> mValues{};
    };

    /** Why a value doesn't fit the parameter it was set for, or empty. */
    MKT_NODISCARD auto DescribeParameters( const shaders::ShaderParameterLayout &layout ) -> eastl::string;

    // =================================================
    // The shaders of a project
    // =================================================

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

        // A resource the recorded calls use.
        struct Import {
            eastl::shared_ptr<UserBuffer> mUserBuffer{};
            eastl::shared_ptr<UserTexture> mUserTexture{};
            bool mIsWritten{};// by one of the calls

            // In the graph.
            FGBufferHandle mBuffer{};
            FGTextureHandle mTexture{};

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
        auto CollectImports() -> void;
        auto Upload( TransferContext &context ) -> void;
        auto Replay( ComputeContext &context ) -> void;

        // Waits for earlier writes and changes textures as the uses need.
        auto PrepareUses( ComputeContext &context, eastl::span<const UserResourceUse> uses ) -> void;
        auto AddImport( const eastl::shared_ptr<UserBuffer> &buffer, const eastl::shared_ptr<UserTexture> &texture, bool writes ) -> void;

        // For the graph: those that are written by a call, or those that aren't.
        MKT_NODISCARD auto GetBuffers( bool areWritten ) const -> eastl::vector<FGFrameBuffer>;
        MKT_NODISCARD auto GetTextures( bool areWritten ) const -> eastl::vector<FGFrameTexture>;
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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_USER_SHADER_WORLD_HH
