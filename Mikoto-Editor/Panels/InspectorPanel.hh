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

#ifndef MIKOTO_PANELS_INSPECTOR_PANEL_HH
#define MIKOTO_PANELS_INSPECTOR_PANEL_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/vector.h>

#include <Application/AudioInspector.hh>
#include <Application/SmokeInspector.hh>
#include <Application/PrefabInspector.hh>
#include <Application/LodInspector.hh>
#include <Application/SceneUndo.hh>
#include <Application/TerrainProperties.hh>
#include <Application/UndoGestureTracker.hh>

#include <Assets/AssetTexture.hh>

#include <Filesystem/Path.hh>

#include <ImGui/TextEditor.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/Component.hh>
#include <Scene/Actor.hh>

namespace mikoto::editor {
    class BackgroundTasks;
    struct EditorState;

    /** What the Inspector panel is made with. */
    struct InspectorPanelCreateInfo {
        EditorState *mState{};
        BackgroundTasks *mBackgroundTasks{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The components of the selected actors, or the selected asset. */
    class InspectorPanel final : public Panel {
    public:
        using ComponentUIFunc = void ( InspectorPanel::* )( scene::Actor & );

        explicit InspectorPanel( const InspectorPanelCreateInfo &createInfo );

        auto OnRender( float timeStep ) -> void override;

        /** The scene being edited; null without one. */
        MKT_NODISCARD auto GetActiveScene() const -> scene::World *;

        MKT_NODISCARD auto GetPrefabInspector() -> PrefabInspector &;

        ~InspectorPanel() override = default;

    private:
        // [Internal types]
        struct MeshTexturePreview {
            filesystem::Path mPath{};
            asset::AssetHandle<asset::Texture> mRequest{};
        };

        struct TextureRenderOptions {
            core::u64 mEntity{};
            renderer::SceneRenderSettings mSettings{};
        };

        struct ComponentUiInfo {
            eastl::string mLabel{};
            eastl::string mFileKey{}; /**< in an actor's record */
            core::cstr mGroup{};
            bool ( *mPresent )( const scene::Actor & ){};
            ComponentUIFunc mCallback{};
            void ( *mDraw )( InspectorPanel &, scene::Actor &, eastl::string_view, ComponentUIFunc ){};
        };

    private:
        // [Internal usage]
        template<typename ComponentType>
        auto RegisterComponent( eastl::string label, ComponentUIFunc callback, core::cstr group ) -> void;

        auto DrawComponents( scene::Actor *entity ) -> void;
        auto DrawNameTextInput( scene::Actor *entity ) -> void;

        auto DrawGroomComponentTab( scene::Actor &actor ) -> void;
        auto DrawWaterComponentTab( scene::Actor &entity ) -> void;
        auto DrawCanvasComponentTab( scene::Actor &entity ) -> void;
        auto DrawVehicleComponentTab( scene::Actor &entity ) -> void;
        auto DrawStreamingComponentTab( scene::Actor &actor ) -> void;
        auto DrawAnimatorComponentTab( scene::Actor &entity ) -> void;
        auto DrawSkinMeshComponentTab( scene::Actor &entity ) -> void;
        auto DrawMaterialComponentTab( scene::Actor &entity ) -> void;
        auto DrawWindAreaComponentTab( scene::Actor &entity ) -> void;
        auto DrawSkyLightComponentTab( scene::Actor &entity ) -> void;
        auto DrawTransformComponentTab( scene::Actor &entity ) -> void;
        auto DrawLandscapeComponentTab( scene::Actor &entity ) -> void;
        auto DrawBehavioursComponentTab( scene::Actor &entity ) -> void;
        auto DrawVehicleWheelComponentTab( scene::Actor &entity ) -> void;
        auto DrawWaterInteractorComponentTab( scene::Actor &entity ) -> void;
        auto DrawWaterSimulationComponentTab( scene::Actor &entity ) -> void;
        auto DrawRiverComponentTab( scene::Actor &entity ) -> void;
        auto DrawDryAreaComponentTab( scene::Actor &entity ) -> void;
        auto DrawCloudInteractionComponentTab( scene::Actor &entity ) -> void;
        auto AssignScriptPayload( scene::Actor &entity, const ImGuiPayload &payload ) -> void;
        template<typename Component>
        auto DrawExtendedPhysicsComponentTab( scene::Actor &entity ) -> void;
        auto DrawScriptPreview( const filesystem::Path &path, scripting::ScriptLanguage language ) -> void;

        auto DrawTextComponentTab( scene::Actor &entity ) -> void;
        auto DrawSequencePlayerComponentTab( scene::Actor &entity ) -> void;
        auto DrawLightComponentTab( scene::Actor &entity ) -> void;
        auto DrawDecalComponentTab( scene::Actor &entity ) -> void;
        auto DrawAudioComponentTab( scene::Actor &entity ) -> void;
        auto DrawVideoComponentTab( scene::Actor &entity ) -> void;
        auto DrawRenderComponentTab( scene::Actor &entity ) -> void;
        auto DrawCameraComponentTab( scene::Actor &entity ) -> void;
        auto DrawPhysicsComponentTab( scene::Actor &entity ) -> void;
        auto DrawMeshInfo( scene::MeshComponent &component ) -> void;
        auto DrawTilemapComponentTab( scene::Actor &entity ) -> void;
        auto DrawShadowCaster2DComponentTab( scene::Actor &entity ) -> void;
        auto DrawSpringArmComponentTab( scene::Actor &entity ) -> void;
        auto DrawKeepInViewComponentTab( scene::Actor &entity ) -> void;
        auto DrawNetworkActorComponentTab( scene::Actor &entity ) -> void;
        auto DrawUiDocumentComponentTab( scene::Actor &entity ) -> void;
        auto DrawAudioMixerComponentTab( scene::Actor &entity ) -> void;
        auto DrawPostProcessComponentTab( scene::Actor &entity ) -> void;
        auto DrawBoxColliderComponentTab( scene::Actor &entity ) -> void;
        auto DrawMeshColliderComponentTab( scene::Actor &entity ) -> void;
        auto DrawAudioListenerComponentTab( scene::Actor &entity ) -> void;
        auto DrawMusicComponentTab( scene::Actor &entity ) -> void;
        auto DrawEchoAreaComponentTab( scene::Actor &entity ) -> void;
        auto DrawTextureRenderComponentTab( scene::Actor &entity ) -> void;
        auto DrawSpriteRendererComponentTab( scene::Actor &entity ) -> void;
        auto DrawSphereColliderComponentTab( scene::Actor &entity ) -> void;
        auto DrawOutlineComponentTab( scene::Actor &entity ) -> void;
        auto DrawReflectionProbeComponentTab( scene::Actor &entity ) -> void;
        auto DrawProbeVolumeComponentTab( scene::Actor &entity ) -> void;
        auto DrawNavigationSurfaceComponentTab( scene::Actor &entity ) -> void;
        auto DrawNavigationAgentComponentTab( scene::Actor &entity ) -> void;
        auto DrawMorphTargetsComponentTab( scene::Actor &entity ) -> void;
        auto DrawBlinkComponentTab( scene::Actor &entity ) -> void;
        auto DrawLipSyncComponentTab( scene::Actor &entity ) -> void;
        auto DrawSmokeComponentTab( scene::Actor &entity ) -> void;
        auto DrawDestructibleComponentTab( scene::Actor &entity ) -> void;
        auto DrawWeatherComponentTab( scene::Actor &entity ) -> void;
        auto DrawSplineComponentTab( scene::Actor &entity ) -> void;
        auto DrawAudioMixerGroupComponentTab( scene::Actor &entity ) -> void;
        auto DrawCapsuleColliderComponentTab( scene::Actor &entity ) -> void;
        auto DrawAreaLightOptions( scene::LightComponent &component ) -> void;
        auto DrawCameraShakeSourceComponentTab( scene::Actor &entity ) -> void;
        auto DrawParticleSimulatorComponentTab( scene::Actor &entity ) -> void;
        auto DrawPostProcessVolumeComponentTab( scene::Actor &entity ) -> void;
        template<typename Component>
        auto DrawVolumeComponentTab( scene::Actor &entity ) -> void;

    private:
        EditorState *mState{};
        BackgroundTasks *mBackgroundTasks{};

        // One undo step per finished edit, pinned to the actor it started on.
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};
        AudioInspector mAudio{};
        PrefabInspector mPrefabInspector{};
        core::u64 mUndoActor{};

        eastl::vector<MeshTexturePreview> mMeshTexturePreviews{};
        TerrainLayerPreviews mTerrainLayerPreviews{};
        SmokeInspector mSmokeInspector{};
        eastl::string mTerrainConfigurationError{};
        core::u64 mTerrainConfigurationActor{};
        bool mMeshInfoDrawn{};
        LodInspector mLodInspector{};

        const scene::World *mParticleScene{};
        core::u64 mParticleEntity{};
        core::usize mParticleEmitter{};

        const scene::World *mTextureRenderScene{};
        eastl::vector<TextureRenderOptions> mTextureRenderOptions{};

        eastl::fixed_vector<ComponentUiInfo, 20> mComponentUis{};

        eastl::vector<char> mNameBuffer{};
        eastl::string mNameSource{};
        core::u64 mNameEntity{};

        core::float3 mRotationCenter{};
        core::u64 mRotationEntity{};
        bool mRotating{};

        bool mScriptEditorLaunchFailed{};
        const void *mNameScene{};
        eastl::vector<char> mCanvasTextBuffer{};
        eastl::vector<char> mCanvasNameBuffer{};

        // The behaviour slot whose script the preview shows.
        core::u64 mPreviewSlot{};
        filesystem::Path mScriptPreviewPath{};
        eastl::string mScriptPreviewText{};
        imgui::TextEditor mTextEditor{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_INSPECTOR_PANEL_HH
