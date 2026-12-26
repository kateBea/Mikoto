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


#ifndef MIKOTO_SCRIPT_RENDERING_HH
#define MIKOTO_SCRIPT_RENDERING_HH

// Passes of a project in the engine's frame, and buffers read back from the graphics card.
//
//     class Heatmap final : public RenderPass {
//     public:
//         auto Register( FrameGraph &graph, const View &view ) -> void override {
//             const auto heat{ graph.CreateTexture( "Heat", view.GetSize() / 2.0f, GraphicsFormat::eR16Float ) };
//             SetResource( mGather, "heat", heat );
//
//             graph.AddTask( PassTask::Compute( "Heat_Gather" )
//                 .Reads( view.GetDepth() )
//                 .Writes( heat )
//                 .Executes( [this, heat]( const TaskContext &context ) { context.DispatchPixels( mGather, "Gather", heat ); } ) );
//         }
//     };
//
//     AddRenderPass( *this, std::make_shared<Heatmap>(), ViewStage::eAfterTransparency );

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include "MikotoReflection.hh"

namespace mikoto::script {

    /** Where in a view's frame a pass runs. */
    enum class ViewStage : std::int32_t {
        eBeforeLighting,    /**< depth and normals exist, the picture doesn't yet */
        eAfterTransparency, /**< the lit scene, in light before tone mapping */
        eAfterDepthOfField, /**< the same, after lens blur and temporal anti-aliasing */
        eAfterToneMapping,  /**< display colors, below the interface */
    };

    /** A texture or buffer of a pass, or one of its view. */
    struct PassResource {
        /** The order is the engine's ( UserPassResource ). */
        enum class Kind : std::int32_t {
            eColor,
            eDepth,
            eNormals,
            eMotion,
            eScene,
            eTexture,
            eBuffer,
        };

        Kind mKind{ Kind::eColor };
        std::int32_t mIndex{};
    };

    /** The size of a view, or a part of it: GetSize() / 2.0f is half its width and height, whatever size it gets. */
    struct ViewSize {
        float mScale{ 1.0f };

        auto operator/( float divisor ) const -> ViewSize {
            return { .mScale = mScale / divisor };
        }

        auto operator*( float factor ) const -> ViewSize {
            return { .mScale = mScale * factor };
        }
    };

    /** The views that show the scene, as a pass sees them. */
    class View final {
    public:
        /** Its size, for textures that follow it. */
        auto GetSize() const -> ViewSize {
            return {};
        }

        /** The picture so far. Passes draw into it. */
        auto GetColor() const -> PassResource {
            return { .mKind = PassResource::Kind::eColor };
        }

        /** The depth of the scene. A shader reads it with SampleDepth, or as a Texture. */
        auto GetDepth() const -> PassResource {
            return { .mKind = PassResource::Kind::eDepth };
        }

        /** The directions of the surfaces. */
        auto GetNormals() const -> PassResource {
            return { .mKind = PassResource::Kind::eNormals };
        }

        /** How each pixel moved since the last frame. Only with temporal anti-aliasing. */
        auto GetMotion() const -> PassResource {
            return { .mKind = PassResource::Kind::eMotion };
        }

        /** The scene for rays, a RayScene in the shader. Only where Graphics::GetSupportsRays. */
        auto GetScene() const -> PassResource {
            return { .mKind = PassResource::Kind::eScene };
        }
    };

    /** Gives a shader something of a pass or of its view. */
    inline auto SetResource( const ComputeShader &shader, std::string_view name, const PassResource &resource ) -> void {
        PassRecord::SetComputeResource( shader, name, static_cast<std::int32_t>( resource.mKind ), resource.mIndex );
    }

    inline auto SetResource( const ShaderMaterial &material, std::string_view name, const PassResource &resource ) -> void {
        PassRecord::SetMaterialResource( material, name, static_cast<std::int32_t>( resource.mKind ), resource.mIndex );
    }

    /** What a task can do. The parameters of a shader are those it has at the call. */
    class TaskContext final {
    public:
        TaskContext( PassRecord record, std::int32_t task )
            : mRecord{ std::move( record ) },
              mTask{ task } {
        }

        /** Runs an entry point with this many threads. */
        auto Dispatch( const ComputeShader &shader, std::string_view entryPoint, std::int32_t threadsX, std::int32_t threadsY = 1, std::int32_t threadsZ = 1 ) const -> void {
            mRecord.Dispatch( mTask, shader, entryPoint, threadsX, threadsY, threadsZ );
        }

        /** Runs an entry point with a thread for each pixel of a texture. */
        auto DispatchPixels( const ComputeShader &shader, std::string_view entryPoint, const PassResource &texture ) const -> void {
            mRecord.DispatchPixels( mTask, shader, entryPoint, static_cast<std::int32_t>( texture.mKind ), texture.mIndex );
        }

        /** Draws without a mesh: the vertex shader makes the corners from their number. */
        auto Draw( const ShaderMaterial &material, std::int32_t vertices, std::int32_t instances = 1 ) const -> void {
            mRecord.Draw( mTask, material, vertices, instances );
        }

        /** Draws over the whole picture. The vertex shader returns GetFullScreenVertex. */
        auto DrawFullScreen( const ShaderMaterial &material ) const -> void {
            constexpr std::int32_t kCorners{ 3 };
            Draw( material, kCorners );
        }

    private:
        PassRecord mRecord{};
        std::int32_t mTask{};
    };

    /** A step of a pass, with everything it touches declared, so that the engine can order it and wait where it has to. */
    class PassTask final {
    public:
        /** A step that dispatches compute shaders. */
        static auto Compute( std::string name ) -> PassTask {
            return PassTask{ std::move( name ), false };
        }

        /** A step that draws. */
        static auto Raster( std::string name ) -> PassTask {
            return PassTask{ std::move( name ), true };
        }

        /** Its shaders read this. */
        template<typename Resource>
        auto Reads( const Resource &resource ) -> PassTask & {
            return Use( Access::eRead, resource );
        }

        /** Its shaders write this, and may read it too. */
        template<typename Resource>
        auto Writes( const Resource &resource ) -> PassTask & {
            return Use( Access::eWrite, resource );
        }

        /** It draws into this. */
        template<typename Resource>
        auto ColorAttachment( const Resource &resource ) -> PassTask & {
            return Use( Access::eTarget, resource );
        }

        /** What it draws is hidden behind what is nearer in this. */
        auto DepthAttachment( const PassResource &resource ) -> PassTask & {
            return Use( Access::eDepth, resource );
        }

        /** What to do, called with every update of the game, after the scripts. */
        auto Executes( std::function<void( const TaskContext & )> execute ) -> PassTask & {
            mExecute = std::move( execute );
            return *this;
        }

    private:
        friend class FrameGraph;

        // The order is the engine's ( UserPassAccess ).
        enum class Access : std::int32_t {
            eRead,
            eWrite,
            eTarget,
            eDepth,
        };

        PassTask( std::string name, bool draws )
            : mName{ std::move( name ) },
              mDraws{ draws } {
        }

        auto Use( Access access, const PassResource &resource ) -> PassTask & {
            mUses.push_back( [access, resource]( const PassRecord &record, std::int32_t task ) {
                record.AddUse( task, static_cast<std::int32_t>( access ), static_cast<std::int32_t>( resource.mKind ), resource.mIndex );
            } );
            return *this;
        }

        auto Use( Access access, const GraphicsBuffer &buffer ) -> PassTask & {
            mUses.push_back( [access, buffer]( const PassRecord &record, std::int32_t task ) {
                record.AddBufferUse( task, static_cast<std::int32_t>( access ), buffer );
            } );
            return *this;
        }

        auto Use( Access access, const RenderTexture &texture ) -> PassTask & {
            mUses.push_back( [access, texture]( const PassRecord &record, std::int32_t task ) {
                record.AddTextureUse( task, static_cast<std::int32_t>( access ), texture );
            } );
            return *this;
        }

    private:
        std::string mName{};
        bool mDraws{};
        std::vector<std::function<void( const PassRecord &, std::int32_t )>> mUses{};
        std::function<void( const TaskContext & )> mExecute{};
    };

    /** Takes a pass's declarations. */
    class FrameGraph final {
    public:
        explicit FrameGraph( PassRecord record )
            : mRecord{ std::move( record ) } {
        }

        /** A texture that lasts for the frame, sized after the view. */
        auto CreateTexture( std::string_view name, ViewSize size, GraphicsFormat format ) -> PassResource {
            return { .mKind = PassResource::Kind::eTexture, .mIndex = mRecord.AddTexture( name, 0, 0, size.mScale, format ) };
        }

        /** A texture that lasts for the frame. */
        auto CreateTexture( std::string_view name, std::int32_t width, std::int32_t height, GraphicsFormat format ) -> PassResource {
            return { .mKind = PassResource::Kind::eTexture, .mIndex = mRecord.AddTexture( name, width, height, 1.0f, format ) };
        }

        /** A buffer that lasts for the frame, of the shader's element. */
        template<typename Element>
        auto CreateBuffer( std::string_view name, std::int32_t count ) -> PassResource {
            return { .mKind = PassResource::Kind::eBuffer, .mIndex = mRecord.AddBuffer( name, count, static_cast<std::int32_t>( sizeof( Element ) ) ) };
        }

        /** Adds a step. Steps run in this order, as far as they depend on each other. */
        auto AddTask( const PassTask &task ) -> void {
            if ( !task.mExecute ) {
                throw std::logic_error{ "the task '" + task.mName + "' does nothing: give it Executes" };
            }

            const auto index{ mRecord.AddTask( task.mName, task.mDraws ) };

            for ( const auto &use: task.mUses ) {
                use( mRecord, index );
            }

            mTasks.push_back( { .mIndex = index, .mExecute = task.mExecute } );
        }

        /** Puts it into the frame. */
        auto Start( ViewStage stage ) const -> void {
            mRecord.Start( static_cast<std::int32_t>( stage ) );
        }

        /** Records every task anew. */
        auto Record() const -> void {
            for ( const auto &task: mTasks ) {
                mRecord.Clear( task.mIndex );
                task.mExecute( TaskContext{ mRecord, task.mIndex } );
            }
        }

    private:
        // [Internal types]
        struct Recorder {
            std::int32_t mIndex{};
            std::function<void( const TaskContext & )> mExecute{};
        };

    private:
        PassRecord mRecord{};
        std::vector<Recorder> mTasks{};
    };

    /** A project's own pass: textures, buffers and tasks, declared once and run in every frame. */
    class RenderPass {
    public:
        virtual ~RenderPass() = default;

        /** Declares what the pass uses and does. */
        virtual auto Register( FrameGraph &graph, const View &view ) -> void = 0;
    };

    /** The module's passes, and its buffers on their way back from the graphics card. They end with their behaviours. */
    class RenderSchedule final {
    public:
        static auto Add( const Behaviour &owner, std::shared_ptr<RenderPass> pass, ViewStage stage ) -> void {
            Remove( pass.get() );

            FrameGraph graph{ PassRecord::Create( typeid( *pass ).name() ) };
            pass->Register( graph, View{} );
            graph.Start( stage );

            GetPasses().push_back( {
                .mOwner = &owner,
                .mWorld = owner.GetReference().mWorld,
                .mPass = std::move( pass ),
                .mGraph = std::move( graph ),
            } );
        }

        static auto Remove( const RenderPass *pass ) -> void {
            std::erase_if( GetPasses(), [&]( const ActivePass &active ) { return active.mPass.get() == pass; } );
        }

        static auto AddRead( const Behaviour &owner, const GraphicsBuffer &buffer, std::function<void( std::span<const std::byte> )> read ) -> void {
            GetReads().push_back( {
                .mOwner = &owner,
                .mWorld = owner.GetReference().mWorld,
                .mReadback = buffer.RequestRead(),
                .mRead = std::move( read ),
            } );
        }

        static auto EndOwner( const Behaviour &owner ) -> void {
            std::erase_if( GetPasses(), [&]( const ActivePass &active ) { return active.mOwner == &owner; } );
            std::erase_if( GetReads(), [&]( const PendingRead &pending ) { return pending.mOwner == &owner; } );
        }

        /** After the scripts of an update: hands out the buffers that arrived and records the passes. */
        static auto Tick( std::uint64_t world, const std::function<void( const std::string & )> &report ) -> void {
            // Index loops: a callback can ask for the next read, or take a pass out.
            for ( std::size_t index{}; index < GetReads().size(); ) {
                if ( GetReads()[index].mWorld != world || !GetReads()[index].mReadback.GetIsDone() ) {
                    ++index;
                    continue;
                }

                const auto pending{ std::move( GetReads()[index] ) };
                GetReads().erase( GetReads().begin() + static_cast<std::ptrdiff_t>( index ) );

                try {
                    const auto bytes{ pending.mReadback.GetData() };
                    pending.mRead( bytes );
                }
                catch ( const std::exception &error ) {
                    report( std::string{ "ReadAsync: " } + error.what() );
                }
            }

            for ( std::size_t index{}; index < GetPasses().size(); ++index ) {
                const auto active{ GetPasses()[index] };

                if ( active.mWorld != world ) {
                    continue;
                }

                try {
                    active.mGraph.Record();
                }
                catch ( const std::exception &error ) {
                    // It would fail in every frame.
                    Remove( active.mPass.get() );
                    report( std::string{ "a render pass was taken out of the frame: " } + error.what() );
                }
            }
        }

    private:
        // [Internal types]
        struct ActivePass {
            const Behaviour *mOwner{};
            std::uint64_t mWorld{};
            std::shared_ptr<RenderPass> mPass{};
            FrameGraph mGraph;
        };

        struct PendingRead {
            const Behaviour *mOwner{};
            std::uint64_t mWorld{};
            GraphicsReadback mReadback{};
            std::function<void( std::span<const std::byte> )> mRead{};
        };

    private:
        // [Internal usage]
        static auto GetPasses() -> std::vector<ActivePass> & {
            static std::vector<ActivePass> passes{};
            return passes;
        }

        static auto GetReads() -> std::vector<PendingRead> & {
            static std::vector<PendingRead> reads{};
            return reads;
        }
    };

    /** Puts @p pass into every view of the scene until @p owner ends or RemoveRenderPass. It calls Register once, at once. */
    inline auto AddRenderPass( const Behaviour &owner, std::shared_ptr<RenderPass> pass, ViewStage stage ) -> void {
        RenderSchedule::Add( owner, std::move( pass ), stage );
    }

    inline auto RemoveRenderPass( const std::shared_ptr<RenderPass> &pass ) -> void {
        RenderSchedule::Remove( pass.get() );
    }

    /**
     * Calls back with the buffer's bytes as they are after the dispatches called so far: a few frames later, without the
     * game waiting for the graphics card. Not at all when @p owner ends before that.
     */
    inline auto ReadAsync( const Behaviour &owner, const GraphicsBuffer &buffer, std::function<void( std::span<const std::byte> )> read ) -> void {
        RenderSchedule::AddRead( owner, buffer, std::move( read ) );
    }

}// namespace mikoto::script

#endif// MIKOTO_SCRIPT_RENDERING_HH
