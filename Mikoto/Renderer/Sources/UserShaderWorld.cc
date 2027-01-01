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


#include <algorithm>
#include <atomic>
#include <cstring>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/FrameGraphResourceManager.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/UserShaders/UserShaderWorld.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr cstr kWorldWork{ "Project shaders" };
    static constexpr cstr kUploadTask{ "ProjectShaders_Upload" };
    static constexpr cstr kCallTask{ "ProjectShaders_Calls" };

    // Updates that the GPU Device catches up with in one frame.
    static constexpr usize kMaxWaitingUpdates{ 8 };

    // Frames until a copy is surely finished: the processor is at most two ahead of the GPU Device.
    static constexpr u64 kReadbackFrames{ 3 };

    // The frame record goes first, then the parameters of the calls.
    static constexpr usize kFrameBytes{ ( sizeof( UserShaderFrame ) + UserShaderParameters::kAlignment - 1 ) / UserShaderParameters::kAlignment * UserShaderParameters::kAlignment };

    static auto AlignParameters( usize bytes ) -> usize {
        return ( bytes + UserShaderParameters::kAlignment - 1 ) / UserShaderParameters::kAlignment * UserShaderParameters::kAlignment;
    }

    // [Samplers]

    auto UserSamplers::Create( FrameGraph &graph ) -> UserSamplers {
        const auto create{ [&]( cstr name, rhi::SamplerFilter filter, rhi::SamplerWrapMode wrap ) {
            return graph.Create( FGSamplerDescription{}
                .SetName( name )
                .SetFilter( filter )
                .SetWrap( wrap ) );
        } };

        return UserSamplers{
            .mLinearWrap = create( "ProjectShaders_LinearWrap", rhi::SamplerFilter::eLinear, rhi::SamplerWrapMode::eRepeat ),
            .mLinearClamp = create( "ProjectShaders_LinearClamp", rhi::SamplerFilter::eLinear, rhi::SamplerWrapMode::eClampToEdge ),
            .mPointWrap = create( "ProjectShaders_PointWrap", rhi::SamplerFilter::eNearest, rhi::SamplerWrapMode::eRepeat ),
            .mPointClamp = create( "ProjectShaders_PointClamp", rhi::SamplerFilter::eNearest, rhi::SamplerWrapMode::eClampToEdge ),
        };
    }

    auto UserSamplers::Fill( PassContext &context, UserShaderFrame &frame ) const -> void {
        frame.mLinearWrap = context.GetSampler( mLinearWrap );
        frame.mLinearClamp = context.GetSampler( mLinearClamp );
        frame.mPointWrap = context.GetSampler( mPointWrap );
        frame.mPointClamp = context.GetSampler( mPointClamp );
    }

    // [Memory]

    auto UserCallMemory::Clear() -> void {
        mBytes.clear();
        mUses.clear();
    }

    auto UserCallMemory::Pack( const UserShaderParameters &values, const shaders::ShaderParameterLayout &layout, UserCallParameters &parameters ) -> eastl::string {
        const auto firstByte{ AlignParameters( mBytes.size() ) };
        const auto firstUse{ mUses.size() };
        auto error{ values.Pack( layout, mBytes, mUses ) };

        if ( error.empty() ) {
            parameters = {
                .mFirstByte = firstByte,
                .mByteCount = mBytes.size() - firstByte,
                .mFirstUse = as<u32>( firstUse ),
                .mUseCount = as<u32>( mUses.size() - firstUse ),
            };
        }

        return error;
    }

    auto UserCallMemory::TakeBytes( eastl::span<const ubyte> bytes ) -> usize {
        const auto first{ AlignParameters( mBytes.size() ) };
        mBytes.resize( first );
        mBytes.insert( mBytes.end(), bytes.begin(), bytes.end() );

        return first;
    }

    auto UserCallMemory::Take( const UserCallMemory &other, const UserCallParameters &parameters ) -> UserCallParameters {
        const auto uses{ other.GetUses( parameters ) };
        const auto firstUse{ as<u32>( mUses.size() ) };
        mUses.insert( mUses.end(), uses.begin(), uses.end() );

        return UserCallParameters{
            .mFirstByte = TakeBytes( { other.mBytes.data() + parameters.mFirstByte, parameters.mByteCount } ),
            .mByteCount = parameters.mByteCount,
            .mFirstUse = firstUse,
            .mUseCount = parameters.mUseCount,
        };
    }

    auto UserCallMemory::GetUses( const UserCallParameters &parameters ) const -> eastl::span<const UserResourceUse> {
        return { mUses.data() + parameters.mFirstUse, parameters.mUseCount };
    }

    // [Readback]

    auto UserReadback::IsReady() const -> bool {
        return mRecordedFrame != 0 && RenderSystem::Get().GetFrameIndex() >= mRecordedFrame + kReadbackFrames;
    }

    auto UserReadback::Read() const -> eastl::vector<ubyte> {
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        auto buffer{ mBuffer };
        eastl::vector<ubyte> bytes( mSize );

        if ( const auto *data{ device.Map( buffer.GetPtr() ) } ) {
            std::memcpy( bytes.data(), data, bytes.size() );
            device.UnMap( buffer.GetPtr() );
        }

        return bytes;
    }

    // [Draws]

    // Whether a camera sees a box. Boxes beyond an edge of the picture don't count; those behind the far plane do.
    static auto IsVisible( const float4x4 &viewProjection, const float3 &center, const float3 &extent ) -> bool {
        constexpr u32 kCorners{ 8 };
        u32 left{};
        u32 right{};
        u32 below{};
        u32 above{};
        u32 behind{};

        for ( u32 corner{}; corner < kCorners; ++corner ) {
            const float3 side{ ( corner & 1u ) != 0 ? 1.0f : -1.0f, ( corner & 2u ) != 0 ? 1.0f : -1.0f, ( corner & 4u ) != 0 ? 1.0f : -1.0f };
            const auto clip{ viewProjection * float4{ center + extent * side, 1.0f } };
            left += clip.x < -clip.w ? 1 : 0;
            right += clip.x > clip.w ? 1 : 0;
            below += clip.y < -clip.w ? 1 : 0;
            above += clip.y > clip.w ? 1 : 0;
            behind += clip.w <= 0.0f ? 1 : 0;
        }

        return left < kCorners && right < kCorners && below < kCorners && above < kCorners && behind < kCorners;
    }

    // Parameters made for another version of the shader mean something else to this one; the next update draws again.
    auto UserDraw::IsShown( const float4x4 &viewProjection ) const -> bool {
        return mShader->GetRevision() == mShaderRevision && ( mExtent == float3{ 0.0f } || IsVisible( viewProjection, mCenter, mExtent ) );
    }

    // [Passes]

    auto UserPassTexture::GetSize( uint2 view ) const -> uint2 {
        return mSize.x != 0 && mSize.y != 0 ? mSize : glm::max( uint2{ float2{ view } * mViewScale }, uint2{ 1 } );
    }

    auto UserPass::UsesScene() const -> bool {
        return eastl::any_of( mTasks.begin(), mTasks.end(), []( const UserPassTask &task ) {
            return eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) {
                return !use.mBuffer && !use.mTexture && use.mResource.mKind == UserPassResource::Kind::eScene;
            } );
        } );
    }

    auto CheckPass( const UserPass &pass ) -> eastl::string {
        const auto isSame{ []( const UserPassUse &left, const UserPassUse &right ) {
            return left.mBuffer == right.mBuffer && left.mTexture == right.mTexture && ( left.mBuffer || left.mTexture || left.mResource == right.mResource );
        } };

        if ( pass.mTasks.empty() ) {
            return "The pass has no tasks.";
        }

        for ( const auto &task: pass.mTasks ) {
            const auto targets{ eastl::count_if( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eTarget; } ) };

            if ( task.mDraws && targets != 1 ) {
                return string::Format( "The task '{}' needs one target to draw into.", task.mName.c_str() );
            }

            if ( !task.mDraws && targets != 0 ) {
                return string::Format( "The task '{}' computes and cannot have a target to draw into.", task.mName.c_str() );
            }

            const bool hasDepth{ eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eDepth; } ) };
            const bool drawsIntoView{ eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) {
                return use.mAccess == UserPassAccess::eTarget && !use.mTexture && use.mResource.mKind == UserPassResource::Kind::eColor;
            } ) };

            if ( hasDepth && !drawsIntoView ) {
                return string::Format( "The task '{}' draws against the view's depth, so its target has to be the view's color.", task.mName.c_str() );
            }

            for ( usize index{}; index < task.mUses.size(); ++index ) {
                const auto &use{ task.mUses[index] };
                const bool isImage{ !use.mBuffer && !use.mTexture };

                if ( isImage && use.mAccess == UserPassAccess::eWrite && use.mResource.mKind != UserPassResource::Kind::eTexture && use.mResource.mKind != UserPassResource::Kind::eBuffer ) {
                    return string::Format( "The task '{}' writes one of the view's own images. Draw into its color instead.", task.mName.c_str() );
                }

                if ( isImage && use.mResource.mKind == UserPassResource::Kind::eColor && pass.mStage == UserPassStage::eBeforeLighting ) {
                    return string::Format( "The task '{}' uses the view's color, which doesn't exist before lighting.", task.mName.c_str() );
                }

                for ( usize other{ index + 1 }; other < task.mUses.size(); ++other ) {
                    if ( isSame( use, task.mUses[other] ) && use.mAccess != task.mUses[other].mAccess ) {
                        return string::Format( "The task '{}' both reads and writes one resource. Split it into two tasks.", task.mName.c_str() );
                    }
                }
            }
        }

        return {};
    }

    static auto GetNextPassRevision() -> u64 {
        static std::atomic<u64> next{};
        return ++next;
    }

    // [World]

    UserShaderWorld::UserShaderWorld( WorldRenderState &state )
        : mState{ state } {
    }

    auto UserShaderWorld::BeginUpdate( f64 time, f32 delta ) -> void {
        mTime = time;
        mDeltaTime = delta;

        mDraws.clear();
        mDrawMemory.Clear();

        if ( mCalls.empty() ) {
            mUpdates.clear();
        }

        mUpdates.push_back( mCalls.size() );

        if ( mUpdates.size() > kMaxWaitingUpdates ) {
            DropOldUpdates();
        }
    }

    auto UserShaderWorld::Clear() -> void {
        mCalls.clear();
        mMemory.Clear();
        mUpdates.clear();
        mKnownPipelines.clear();

        mRecordedCalls.clear();
        mRecordedMemory.Clear();
        mImports.clear();
        mWasReplayed = true;

        mDraws.clear();
        mDrawMemory.Clear();

        if ( !mPasses.empty() ) {
            mPasses.clear();
            mPassRevision = 0;
        }
    }

    auto UserShaderWorld::Call( UserCall call ) -> void {
        if ( call.mPipeline ) {
            call.mIsFirst = mKnownPipelines.insert( call.mPipeline.GetPtr() ).second;
        }

        mCalls.push_back( eastl::move( call ) );
    }

    auto UserShaderWorld::Draw( UserDraw draw ) -> void {
        mHasDrawn = true;
        mDraws.push_back( eastl::move( draw ) );
    }

    auto UserShaderWorld::DropOldUpdates() -> void {
        MKT_BEGIN_PROFILER();

        const auto firstKept{ mUpdates[mUpdates.size() - kMaxWaitingUpdates] };
        eastl::vector<UserCall> calls{};
        UserCallMemory memory{};

        // A write that a later one covers entirely.
        const auto isCovered{ [&]( usize index ) {
            const auto &write{ mCalls[index] };

            return eastl::any_of( mCalls.begin() + index + 1, mCalls.end(), [&]( const UserCall &later ) {
                return later.mKind == UserCall::Kind::eWrite && later.mBuffer == write.mBuffer && later.mOffset <= write.mOffset &&
                       later.mOffset + later.mByteCount >= write.mOffset + write.mByteCount;
            } );
        } };

        usize dropped{};

        for ( usize index{}; index < mCalls.size(); ++index ) {
            auto &call{ mCalls[index] };
            const bool isDispatch{ call.mKind == UserCall::Kind::eDispatch || call.mKind == UserCall::Kind::eDispatchIndirect };
            const bool isWrite{ call.mKind == UserCall::Kind::eWrite };

            if ( index < firstKept && ( ( isDispatch && !call.mIsFirst ) || ( isWrite && isCovered( index ) ) ) ) {
                ++dropped;
                continue;
            }

            if ( isDispatch ) {
                call.mParameters = memory.Take( mMemory, call.mParameters );
            }
            else if ( isWrite ) {
                call.mFirstByte = memory.TakeBytes( { mMemory.mBytes.data() + call.mFirstByte, call.mByteCount } );
            }

            calls.push_back( eastl::move( call ) );
        }

        mCalls = eastl::move( calls );
        mMemory = eastl::move( memory );
        mUpdates.erase( mUpdates.begin(), mUpdates.end() - kMaxWaitingUpdates );

        for ( auto &first: mUpdates ) {
            first -= dropped;
        }
    }

    auto UserShaderWorld::AddPass( eastl::shared_ptr<UserPass> pass ) -> void {
        mPasses.push_back( eastl::move( pass ) );
        mPassRevision = GetNextPassRevision();
    }

    auto UserShaderWorld::RemovePass( const UserPass &pass ) -> void {
        const auto removed{ eastl::erase_if( mPasses, [&]( const eastl::shared_ptr<UserPass> &held ) {
            return held.get() == &pass;
        } ) };

        if ( removed != 0 ) {
            mPassRevision = mPasses.empty() ? 0 : GetNextPassRevision();
        }
    }

    auto UserShaderWorld::PrepareWorldGraph() -> void {
        if ( mCalls.empty() ) {
            return;
        }

        mState.GetRenderGraph().AddWork( kWorldWork,
            [this]( FrameGraph &graph ) {
                RegisterWorldGraph( graph );
            },
            [this]( FGResourcePreparationContext &context, Blackboard & ) {
                Prepare( context );
            } );
    }

    auto UserShaderWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        mInfo.mSamplers = UserSamplers::Create( graph );
        mInfo.mParameters = graph.Create( FGBufferDescription{}
            .SetName( "ProjectShaders_CallParameters" )
            .SetSizeBytes( kFrameBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        const auto hasCalls{ [this] {
            return !mWasReplayed;
        } };

        graph.AddTask( FGTask::Transfer( kUploadTask, kPassGroup )
            .CopyDestination( mInfo.mParameters )
            .RunsWhen( hasCalls )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
            } ) );

        // One task for every call, in the order the scripts made them: a sort between two dispatches of one shader stays
        // between them.
        graph.AddTask( FGTask::Compute( kCallTask, kPassGroup )
            .Reads( mInfo.mParameters )
            .KeepAlive()
            .RunsWhen( hasCalls )
            .Executes( [this]( ComputeContext &context ) {
                Replay( context );
            } ) );

        graph.SetFrameResourceSetup( kCallTask, [this]( FGNodeBuilder &builder, Blackboard & ) {
            ImportResources( builder );
        } );
    }

    auto UserShaderWorld::Prepare( FGResourcePreparationContext &context ) -> void {
        // What was prepared but never recorded ( a view that gave up ) goes along with the new calls.
        if ( mWasReplayed ) {
            mRecordedCalls.clear();
            mRecordedMemory.Clear();
        }

        for ( auto &call: mCalls ) {
            if ( call.mPipeline ) {
                call.mParameters = mRecordedMemory.Take( mMemory, call.mParameters );
            }
            else if ( call.mKind == UserCall::Kind::eWrite ) {
                call.mFirstByte = mRecordedMemory.TakeBytes( { mMemory.mBytes.data() + call.mFirstByte, call.mByteCount } );
            }

            mRecordedCalls.push_back( eastl::move( call ) );
        }

        mCalls.clear();
        mMemory.Clear();
        mUpdates.clear();
        mWasReplayed = mRecordedCalls.empty();

        if ( !mWasReplayed ) {
            ( void )context.EnsureBufferCapacity( mInfo.mParameters, kFrameBytes + mRecordedMemory.mBytes.size() );
        }
    }

    auto UserShaderWorld::FindImport( const void *resource ) -> Import * {
        const auto found{ eastl::find_if( mImports.begin(), mImports.end(), [resource]( const Import &import ) {
            return import.mResource == resource;
        } ) };

        return found != mImports.end() ? found : nullptr;
    }

    auto UserShaderWorld::AddImport( FGNodeBuilder &builder, const eastl::shared_ptr<UserBuffer> &buffer, const eastl::shared_ptr<UserTexture> &texture, bool writes ) -> void {
        const void *resource{ buffer ? static_cast<const void *>( buffer.get() ) : texture.get() };

        if ( auto *known{ FindImport( resource ) } ) {
            known->mIsWritten |= writes;
            return;
        }

        mImports.push_back( Import{
            .mResource = resource,
            .mBuffer = buffer ? builder.ImportBuffer( buffer->mStorage ) : FGBufferHandle{},
            .mTexture = texture ? builder.ImportTexture( texture->mStorage ) : FGTextureHandle{},
            .mIsWritten = writes,
        } );
    }

    auto UserShaderWorld::ImportResources( FGNodeBuilder &builder ) -> void {
        mImports.clear();

        if ( mWasReplayed ) {
            return;
        }

        for ( const auto &call: mRecordedCalls ) {
            for ( const auto &use: mRecordedMemory.GetUses( call.mParameters ) ) {
                AddImport( builder, use.mBuffer, use.mTexture, use.mWrites );
            }

            // Copies and group counts have barriers of their own around them, which start from a written buffer.
            if ( call.mBuffer ) {
                AddImport( builder, call.mBuffer, nullptr, true );
            }
        }

        // One declaration for all calls: written when any of them writes.
        for ( auto &import: mImports ) {
            const auto access{ import.mIsWritten ? FGResourceAccess::eWrite : FGResourceAccess::eRead };

            if ( import.mBuffer.mHandle != 0 ) {
                builder.UseResource( import.mBuffer, FGPipelineStage::eComputeShader, access );
            }
            else {
                builder.UseResource( import.mTexture, FGPipelineStage::eComputeShader, access );
                import.mIsSampled = !import.mIsWritten;
            }
        }
    }

    auto UserShaderWorld::Upload( TransferContext &context ) -> void {
        UserShaderFrame frame{
            .mTime = static_cast<f32>( mTime ),
            .mDeltaTime = mDeltaTime,
            .mFrameIndex = static_cast<u32>( RenderSystem::Get().GetFrameIndex() ),
        };
        mInfo.mSamplers.Fill( context, frame );

        context.UploadValue( mInfo.mParameters, 0, frame );
        context.Upload( mInfo.mParameters, kFrameBytes, mRecordedMemory.mBytes.data(), mRecordedMemory.mBytes.size() );
    }

    auto UserShaderWorld::PrepareUses( ComputeContext &context, eastl::span<const UserResourceUse> uses ) -> void {
        bool waitsForBuffers{};

        const auto isInTheWay{ []( const Import &import, bool writes ) {
            return import.mWasWritten || ( writes && import.mWasRead );
        } };

        for ( const auto &use: uses ) {
            auto *import{ FindImport( use.mBuffer ? static_cast<const void *>( use.mBuffer.get() ) : use.mTexture.get() ) };

            if ( !import ) {
                continue;
            }

            if ( use.mBuffer ) {
                waitsForBuffers |= isInTheWay( *import, use.mWrites );
                continue;
            }

            const bool changes{ import->mIsWritten && import->mIsSampled == use.mWrites };

            if ( changes ) {
                context.SetTextureSampled( import->mTexture, !use.mWrites );
                import->mIsSampled = !use.mWrites;
            }
            else if ( isInTheWay( *import, use.mWrites ) && !import->mIsSampled ) {
                context.WaitForWrites( import->mTexture );
            }

            import->mWasRead = !use.mWrites;
            import->mWasWritten = use.mWrites;
        }

        if ( waitsForBuffers ) {
            context.WaitForBufferWrites();

            for ( auto &import: mImports ) {
                if ( import.mBuffer.mHandle != 0 ) {
                    import.mWasRead = false;
                    import.mWasWritten = false;
                }
            }
        }

        for ( const auto &use: uses ) {
            if ( auto *import{ use.mBuffer ? FindImport( use.mBuffer.get() ) : nullptr } ) {
                import->mWasRead = true;
                import->mWasWritten |= use.mWrites;
            }
        }
    }

    auto UserShaderWorld::Replay( ComputeContext &context ) -> void {
        const auto parameters{ context.GetAddress( mInfo.mParameters ) };
        const rhi::IPipeline *bound{};

        const auto forgetBufferUses{ [this] {
            for ( auto &import: mImports ) {
                import.mWasRead &= import.mBuffer.mHandle == 0;
                import.mWasWritten &= import.mBuffer.mHandle == 0;
            }
        } };

        for ( const auto &call: mRecordedCalls ) {
            auto *import{ call.mBuffer ? FindImport( call.mBuffer.get() ) : nullptr };

            switch ( call.mKind ) {
                case UserCall::Kind::eWrite: {
                    context.WriteBuffer( import->mBuffer, call.mOffset, mRecordedMemory.mBytes.data() + call.mFirstByte, call.mByteCount );
                    forgetBufferUses();
                    break;
                }
                case UserCall::Kind::eReadBack: {
                    context.ReadBuffer( import->mBuffer, call.mReadback->mBuffer );
                    call.mReadback->mRecordedFrame = RenderSystem::Get().GetFrameIndex();
                    forgetBufferUses();
                    break;
                }
                case UserCall::Kind::eDispatch:
                case UserCall::Kind::eDispatchIndirect: {
                    PrepareUses( context, mRecordedMemory.GetUses( call.mParameters ) );

                    if ( bound != call.mPipeline.GetPtr() ) {
                        bound = call.mPipeline.GetPtr();
                        context.Bind( call.mPipeline );
                    }

                    context.SetParameters( UserShaderCall{
                        .mParameters = parameters + kFrameBytes + call.mParameters.mFirstByte,
                        .mFrame = parameters,
                    } );

                    if ( call.mKind == UserCall::Kind::eDispatchIndirect ) {
                        context.WaitForArguments();
                        context.DispatchIndirect( import->mBuffer, call.mOffset );
                    }
                    else {
                        context.Dispatch( call.mGroups.x, call.mGroups.y, call.mGroups.z );
                    }

                    break;
                }
            }
        }

        // As the task declared them.
        for ( auto &import: mImports ) {
            if ( import.mTexture.mHandle != 0 && import.mIsWritten && import.mIsSampled ) {
                context.SetTextureSampled( import.mTexture, false );
                import.mIsSampled = false;
            }
        }

        mWasReplayed = true;
    }
}// namespace mikoto::renderer
