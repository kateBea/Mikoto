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

#ifndef MIKOTO_PANELS_PARTICLE_SIMULATION_PANEL_HH
#define MIKOTO_PANELS_PARTICLE_SIMULATION_PANEL_HH

#include <Graphics/Core/SceneRenderer.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleEmitterPreset.hh>

#include <Scene/World.hh>
#include <Scene/SceneCamera.hh>

#include <Application/ParticleGraphEditor.hh>
#include <Application/PreviewEnvironment.hh>
#include <Application/ViewGrid.hh>

#include <EASTL/algorithm.h>

#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>


namespace mikoto::editor {
    struct EditorState;

    /** What the Particle Simulation panel is made with. */
    struct ParticleSimulationPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Independent emitter authoring scene. Nothing is applied to the project until requested. */
    class ParticleSimulationPanel final : public Panel {
    public:
        explicit ParticleSimulationPanel( const ParticleSimulationPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;
        /** Opens a saved recipe without retaining pointers into the active scene. */
        auto OpenAsset( const filesystem::Path& path ) -> void;
        auto EditEffect( const particles::ParticleEffectHandle& effect ) -> void;

        ~ParticleSimulationPanel() override;

    private:
        // [Internal types]

        // Emitters are immutable and every edit makes a new one, so an effect's state is the
        // list of emitter handles ( undo keeps them alive, no copies ) and the user parameters.
        struct UndoState {
            filesystem::Path mPath{};
            eastl::vector<particles::ParticleEmitterHandle> mEmitters{};
            eastl::vector<particles::ParticleUserParameter> mParameters{};

            MKT_NODISCARD friend auto operator==( const UndoState &left, const UndoState &right ) -> bool {
                return left.mPath.GetPath() == right.mPath.GetPath() && left.mParameters == right.mParameters && left.mEmitters.size() == right.mEmitters.size() &&
                       eastl::equal( left.mEmitters.begin(), left.mEmitters.end(), right.mEmitters.begin(),
                           []( const auto &first, const auto &second ) { return first.GetPtr() == second.GetPtr(); } );
            }
        };

    private:
        // [Internal usage]
        auto DrawToolbar() -> void;
        auto DrawSettings() -> void;
        auto DrawDescription() -> void;
        auto InitializePreview() -> void;
        auto DrawEmitterPicker() -> void;
        auto DrawUserParameters() -> void;
        auto DrawEmitterMaterial() -> void;
        auto DrawPreview( core::f32 timeStep ) -> void;

        auto DrawGraph() -> void;
        auto DrawStatistics() -> void;
        auto RefreshPreview() -> void;
        auto SaveAsset( bool saveAs ) -> void;
        auto SelectEmitter( core::usize index ) -> void;
        auto SetPreset( const particles::ParticleEmitterPreset& preset ) -> void;
        auto ReplaceEmitter( particles::ParticleEmitterDescription description ) -> void;

        auto ApplyUndoState( const UndoState &state ) -> void;

        // The mesh the preview emits from: a ball of a metre over the stage. Invalid until loaded.
        MKT_NODISCARD auto MakePreviewMesh( const core::float4x4 &emitter ) const -> particles::ParticleMeshPose;

    private:
        EditorState* mEditorState{};

        eastl::unique_ptr<scene::World> mScene{};
        eastl::unique_ptr<graphics::ISceneRenderer> mRenderer{};
        ViewGrid mGrid{};
        scene::SceneCamera mCamera{};
        entt::entity mSimulator{ entt::null };
        entt::entity mGround{ entt::null };

        eastl::vector<particles::ParticleEmitterHandle> mEmitters{};
        eastl::vector<particles::ParticleUserParameter> mParameters{};// What the effect exposes.
        core::usize mSelectedEmitter{};
        particles::ParticleEmitterDescription mDescription{};// The selected emitter, as edited.
        particles::ParticleSimulationMode mMode{ particles::ParticleSimulationMode::eGpu };

        ParticleGraphEditor mGraph{};
        eastl::optional<ParticleItem> mFocus{};// Selected in the graph: opened in the properties next frame.

        PreviewEnvironment mEnvironment{};
        asset::AssetHandle<asset::Texture> mEnvironmentTexture{};

        filesystem::Path mPath{};
        eastl::string mError{};

        core::f32 mPreviewHeight{ 340.0f };
        core::f32 mYaw{ 35 };
        core::f32 mPitch{ 18 };
        core::f32 mDistance{ 8 };
        core::f32 mTargetHeight{ 1.5f };

        core::f32 mSpeed{ 1 };
        core::f32 mElapsed{};

        core::f32 mBlur{ 1.5f };
        core::f32 mExposure{ 1 };

        bool mShowGround{ true };
        bool mShowGrid{ true };
        bool mStep{};
        bool mUnsaved{};
        UndoGestureTracker<UndoState> mUndoGesture{};
    };
}// namespace mikoto::editor
#endif

