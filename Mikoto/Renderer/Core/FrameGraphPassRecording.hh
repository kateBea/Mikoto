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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_RECORDING_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_RECORDING_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    namespace rhi {
        class DescriptorHeap;
        class IBuffer;
        class ICommandList;
        class IGpuDevice;
        class IPipeline;
        class IPipelineLayout;
        class ITexture;
    }// namespace rhi

    struct FrameGraphPass;
    struct FGNodeControl;
    class FGResourceManager;

    /** Push-constant writes are made of 32-bit values on every backend. */
    inline constexpr core::u32 kParameterAlignment{ 4 };

    /** What a switchable target ( FGTask::SwitchableTarget ) is while its pass records. */
    enum class FGTargetUse {
        eAttachment,
        eSampled,
        eCopySource,
    };

    /** What one pass execution records into. The batch recorder builds it on the stack
     * for each pass; the typed contexts handed to the task are views over it.
     */
    class FGPassRecording final {
    public:
        /** Bindless graphs pass the shared layout; graphs without the device's descriptor heap pass
         * none and bind fixed slots per draw (SetBinding).
         */
        FGPassRecording( FrameGraphPass &pass, const FGNodeControl &control, FGResourceManager &resources, rhi::IGpuDevice *device,
            rhi::IPipelineLayout *layout, rhi::ICommandList &commands,
            GpuProfiler *profiler );

        auto NoteLookUp( FGResourceHandle handle ) -> void;

        /** Checks a use against the pass's declarations; a texture view counts as its storage.
         * An undeclared use is a declaration bug: the graph records no barrier for it and cannot
         * order the pass against the resource's other users. It is logged as an error once per
         * pass and resource, and debug builds stop on it. Until it is fixed the graph treats it
         * as a read that nothing else shares a barrier group with.
         */
        auto NoteUse( FGResourceHandle handle ) -> void;

        /** Remembers a pipeline of the graph that the pass binds ( FrameGraphPass::mPipelines ). */
        auto NotePipeline( FGPipelineHandle pipeline ) -> void;

        /** The parameter block (push constants) for following draws and dispatches.
         * It is pushed once, at the first draw or dispatch after it changes or after a
         * pipeline bind.
         */
        auto SetParameters( const void *data, core::u32 bytes ) -> void;

        /** Marks the block for a new push: after binding a pipeline, or after foreign work
         * (SDK dispatches) that binds its own layout.
         */
        auto InvalidateParameters() -> void;

        /** Pushes the block if it changed since the last push. */
        auto FlushParameters() -> void;

        /** Fixed-slot pipeline bound in a graph without bindless tables; following
         * bindings fill its first binding layout.
         */
        auto SetExplicitPipeline( rhi::IPipeline &pipeline ) -> void;

        /** Sets one fixed slot for following draws and dispatches, replacing an earlier
         * resource of the same kind in that slot.
         */
        auto SetBinding( const rhi::BindingTableItem &item ) -> void;

        /** Binds a table of the current slots if they changed since the last draw. */
        auto FlushBindings() -> void;

        /** Moves a switchable target to its next use with the barrier that takes, outside a render
         * scope. Any other target of the pass stays an attachment: only that use is allowed. */
        auto SwitchTarget( FGTextureHandle target, FGTargetUse use ) -> void;

        /** Ends the pass: switched targets go back to attachments, the state the graph expects. */
        auto RestoreTargets() -> void;

        /** Everything a draw or dispatch needs bound: parameters, then fixed slots. */
        auto PrepareWork() -> void;

        /** Null when the graph isn't timed. */
        MKT_NODISCARD auto GetGpuProfiler() const -> GpuProfiler *;

        MKT_NODISCARD auto IsBindless() const -> bool;
        MKT_NODISCARD auto GetPass() -> FrameGraphPass &;
        MKT_NODISCARD auto GetDevice() -> rhi::IGpuDevice &;
        MKT_NODISCARD auto GetCommands() -> rhi::ICommandList &;
        MKT_NODISCARD auto GetResources() -> FGResourceManager &;
        MKT_NODISCARD auto GetLayout() -> rhi::IPipelineLayout &;
        /** Where shaders find resources by number. Throws in a graph that binds fixed slots. */
        MKT_NODISCARD auto GetDescriptors() -> rhi::DescriptorHeap &;

        /** Native objects behind graph handles, resolved at each use: storage can be
         * replaced, aliased or swapped between frames. Each lookup notes the use.
         */
        MKT_NODISCARD auto GetBuffer( FGBufferHandle handle ) -> rhi::IBuffer *;
        MKT_NODISCARD auto GetTexture( FGTextureHandle handle ) -> rhi::ITexture *;

        /** Native objects for a descriptor index or device address the pass writes into its
         * work. A transfer pass runs no shader, so what it looks up goes into a table and is
         * used by the passes reading that table, which declare it. Every other pass uses it
         * in its own shaders, so the lookup is checked as a use.
         */
        MKT_NODISCARD auto LookUpBuffer( FGBufferHandle handle ) -> rhi::IBuffer *;
        MKT_NODISCARD auto LookUpTexture( FGTextureHandle handle ) -> rhi::ITexture *;

    private:
        static constexpr core::u32 kMaxSwitchableTargets{ 32 };

        // The pass being recorded.
        FrameGraphPass &mPass;
        const FGNodeControl &mControl;

        FGResourceManager &mResources;
        rhi::IGpuDevice *mDevice{};

        rhi::IPipelineLayout *mLayout{};
        rhi::ICommandList &mCommands;
        GpuProfiler *mGpuProfiler{};

        // Where each switchable target that was used stands.
        eastl::fixed_vector<eastl::pair<FGTextureHandle, FGTargetUse>, kMaxSwitchableTargets> mTargetUses{};

        // Fixed-slot state (graphs without bindless tables).
        rhi::IPipeline *mExplicitPipeline{};
        rhi::BindingTableDescription mBindings{};
        bool mBindingsPending{};

        eastl::array<core::ubyte, rhi::kMaxPushConstantSize> mParameters{};
        core::u32 mParameterBytes{};
        bool mParametersPending{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_PASS_RECORDING_HH
