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

#ifndef MIKOTO_APPLICATION_EDITOR_STATE_HH
#define MIKOTO_APPLICATION_EDITOR_STATE_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/memory.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>


#include <Application/AnimationAssignment.hh>
#include <Application/CameraPilot.hh>
#include <Application/GrovePictures.hh>
#include <Application/LensPicture.hh>
#include <Application/PictureGuides.hh>
#include <Application/PlayGuest.hh>
#include <Application/SequenceKeys.hh>
#include <Application/SequencePreview.hh>
#include <Application/AssetImportDialog.hh>
#include <Application/FileDropDialog.hh>
#include <Application/ProjectApiDialog.hh>

#include <Project/ExportSettings.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/ProjectView.hh>
#include <Application/TerrainTools.hh>
#include <Application/TileTools.hh>
#include <Application/TransformSnap.hh>
#include <Application/ActorMultiEdit.hh>
#include <Application/PrefabEditing.hh>
#include <Application/UndoHistory.hh>
#include <Application/WorkspaceOperation.hh>

#include <Assets/AssetAudioClip.hh>
#include <Assets/AssetMaterial.hh>
#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Core.hh>
#include <Engine/Layer.hh>
#include <Core/Registry.hh>

#include <Panels/Panel.hh>

#include <Platform/ActionManager.hh>
#include <Platform/Event.hh>
#include <Platform/InputActions.hh>

#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Game/GameClasses.hh>
#include <Platform/Window.hh>

#include <Project/Project.hh>
#include <Project/ProjectSerializer.hh>

#include <Graphics/Core/FrameDebugger.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Application/ThumbnailRenderer.hh>
#include <Graphics/Modules/Geometry/ImpostorModule.hh>
#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Overlays/PhysicsDebugRenderer.hh>

#include <Rhi/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/TagsAndLayers.hh>

#include <Mcp/McpSettings.hh>

namespace mikoto::imgui {
    enum class TextEditorPalette : core::i32;
}// namespace mikoto::imgui

namespace mikoto::platform {
    class KeyPressedEvent;
    class ContentDroppedEvent;
}// namespace mikoto::platform

namespace mikoto::editor {

    /** The models that come with the editor. */
    enum class PrefabModelType {
        eCube,
        eSphere,
        eCone,
        eCylinder,
        eBunny,
        eMitsuba,
        eTeapot,
        eMissGalaxy,
        eTree01,
        eTree02,
        eTree03,
        eTree04,
        eMedievalDoor,
        eSponza,
        eColorChart,
    };

    /** What fills the window: the panels, or one view alone. */
    enum class ScreenPresentTarget {
        ePanels,
        eScene,
        eGame
    };

    /** A one-shot request between editor parts: the asker sets it, the owner takes it once. */
    template<typename T>
    class EditorRequest {
    public:
        auto Request( T value ) -> void {
            mValue = eastl::move( value );
        }

        MKT_NODISCARD auto Take() -> eastl::optional<T> {
            auto value{ eastl::move( mValue ) };
            mValue.reset();
            return value;
        }

    private:
        eastl::optional<T> mValue{};
    };

    /** A model's clip to edit the events, curves and root motion of. */
    struct ClipSettingsRequest {
        filesystem::Path mModel{};
        eastl::string mClip{};
    };

    /** A picture to cut into sprites, or a `.sprites` file. */
    struct SpriteSheetRequest {
        filesystem::Path mPath{};
        core::u64 mActor{}; /**< whose sprite takes the sheet when it is saved; 0 for nobody's */
    };

    /** A file or a folder that the editor gave another name. */
    struct FileRename {
        filesystem::Path mFrom{};
        filesystem::Path mTo{};

        /** Where @p path is now, whether it was renamed itself or a folder it is in. */
        MKT_NODISCARD auto Follow( const filesystem::Path &path ) const -> filesystem::Path;
    };

    struct ScriptLineRequest {
        filesystem::Path mScript{};
        core::i32 mLine{}; /**< from 1 */
    };

    /** Assets and files a panel was asked to open; the panel that edits each kind takes it. */
    struct EditorOpenRequests {
        // What the graph editors open.
        EditorRequest<core::Ref<asset::Material>> mMaterial{};
        EditorRequest<filesystem::Path> mMaterialFunction{};
        EditorRequest<filesystem::Path> mParameterCollection{};
        EditorRequest<filesystem::Path> mScriptGraph{};
        EditorRequest<filesystem::Path> mScript{};
        EditorRequest<ScriptLineRequest> mScriptLine{};

        // For what has the file open.
        EditorRequest<FileRename> mScriptRename{};
        EditorRequest<FileRename> mShaderRename{};
        EditorRequest<filesystem::Path> mShader{};
        EditorRequest<filesystem::Path> mAnimationGraph{};
        EditorRequest<filesystem::Path> mAnimationRig{};
        EditorRequest<ClipSettingsRequest> mClipSettings{};
        EditorRequest<filesystem::Path> mSequence{};

        /** The model that the Mesh Preview panel shows. */
        EditorRequest<filesystem::Path> mModel{};

        /** The page or style sheet that the Interface Preview panel shows. */
        EditorRequest<filesystem::Path> mInterface{};

        // What the media panels open.
        EditorRequest<asset::AssetRef<asset::AudioClip>> mAudio{};
        EditorRequest<filesystem::Path> mAnimation{};
        EditorRequest<filesystem::Path> mVideo{};

        /** The actor whose channel the Audio Mixer shows. */
        EditorRequest<core::u64> mAudioMixer{};

        /** The actor that the Fracture panel cuts. */
        EditorRequest<core::u64> mFracture{};

        /** The actor whose face the Face shadow panel paints. */
        EditorRequest<core::u64> mFaceShadow{};

        /** The mode the Landscape panel opens in. */
        EditorRequest<TerrainEditMode> mLandscape{};

        EditorRequest<SpriteSheetRequest> mSpriteSheet{};

        /** The prefab to show alone ( EditorPrefabStage ). */
        EditorRequest<filesystem::Path> mPrefab{};

        /** The Tile Palette, for the current tile map. */
        EditorRequest<bool> mTilePalette{};

        /** The Canvas Editor, for the current canvas. */
        EditorRequest<bool> mCanvasEditor{};
    };

    /** What panels may ask the editor to do; the EditorLayer fills these at startup. */
    struct EditorCommands {
        // Assets and Play.
        eastl::function<void( const filesystem::Path &, core::u64 )> mImportAnimationForActor{};
        eastl::function<void( const filesystem::Path &, const core::double3 & )> mPlaceAsset{}; /**< In the scene, at a place in it. */
        eastl::function<void( const filesystem::Path & )> mPlaceAssetInView{}; /**< Where the scene's camera looks. */
        eastl::function<bool( const filesystem::Path &, const core::double3 & )> mPreviewAsset{}; /**< ScenePlacer::Preview, for a frame. */
        eastl::function<void( const filesystem::Path & )> mImportAgain{}; /**< Opens the import window for a model that is there already. */
        eastl::function<filesystem::Path()> mGetProjectAssets{};
        eastl::function<void()> mRequestPlay{};
        eastl::function<void()> mRequestStop{};
        eastl::function<void()> mToggleImmersive{};
        eastl::function<void()> mShowScriptWorkspace{};

        /** The keys bound under a name, such as "Ctrl+S"; empty without any. */
        eastl::function<eastl::string( core::cstr )> mGetShortcut{};

        // Open a file in its editor.
        eastl::function<void( const filesystem::Path & )> mOpenParticle{};
        eastl::function<void( const particles::ParticleEffectHandle & )> mEditParticleEffect{};
        eastl::function<void( const filesystem::Path & )> mOpenScene{};
        eastl::function<void( const filesystem::Path & )> mOpenProject{};
        eastl::function<void( eastl::string_view )> mShowPass{}; /**< In the Frame Graph panel, by the pass's name. */

        /** Closes the editor and starts it again, with a debugger watching if one is given, and with the preferences' graphics
         * API unless another one is. Asks to save first. */
        eastl::function<void( graphics::FrameDebuggerType, eastl::optional<rhi::GraphicsAPI> )> mRestart{};

        /** Saves the project's settings and opens the project again with the graphics API they name. Asks to save the scene first. */
        eastl::function<void()> mRestartWithProjectApi{};

        // Viewport and texture settings.
        eastl::function<void( scene::ProjectionType )> mRequestEditorProjection{};
        eastl::function<bool()> mGetTextureCompression{};
        eastl::function<void( bool )> mSetTextureCompression{};

        /** Project settings, read and written by the Preferences panel. */
        eastl::function<core::u32()> mGetPhysicsStepRate{};
        eastl::function<void( core::u32 )> mSetPhysicsStepRate{};
        eastl::function<eastl::optional<rhi::GraphicsAPI>()> mGetProjectGraphicsApi{};
        eastl::function<void( eastl::optional<rhi::GraphicsAPI> )> mSetProjectGraphicsApi{};
        eastl::function<const platform::InputActionMap *()> mGetInputActions{};
        eastl::function<void( platform::InputActionMap )> mSetInputActions{};
        eastl::function<eastl::span<const scripting::ExecutionOrderEntry>()> mGetExecutionOrder{};
        eastl::function<void( eastl::vector<scripting::ExecutionOrderEntry> )> mSetExecutionOrder{};
        eastl::function<const scene::TagsAndLayers *()> mGetTagsAndLayers{};
        eastl::function<void( scene::TagsAndLayers )> mSetTagsAndLayers{};
        eastl::function<const scripting::GameClasses *()> mGetGameClasses{};
        eastl::function<void( const scripting::GameClasses & )> mSetGameClasses{};
    };

    /** The inherited revision tracks selection identity for picking and gizmo consumers. */
    struct EditorState : core::RevisionTracked {
        /** What the viewport shows besides the scene. */
        struct ViewSettings {
            /** How the viewport's tools are arranged. */
            enum class ToolsLayout : core::u8 {
                eDefault,
                eClassic
            };

            /** The corner that shows the axes. */
            enum class OrientationAnchor : core::u8 {
                eBottomLeft,
                eBottomRight,
                eTopLeft,
                eTopRight
            };

            /** Whose soft-body vertices the viewport shows. */
            enum class SoftBodyVertexVisibility : core::u8 {
                eHidden,
                eSelected,
                eAll
            };

            SoftBodyVertexVisibility mSoftBodyVertexVisibility{ SoftBodyVertexVisibility::eSelected };
            ToolsLayout mToolsLayout{ ToolsLayout::eDefault };
            OrientationAnchor mOrientationAnchor{ OrientationAnchor::eBottomLeft };
            OrientationAnchor mClassicOrientationAnchor{ OrientationAnchor::eBottomLeft };

            // What the overlay draws over the scene.
            bool mShowIcons{ true };
            bool mShowSettingsButton{ true }; /**< The button that opens these settings, which Preferences has too. */
            bool mShowViewportControls{};
            bool mShowCameraFrustums{};
            bool mShowPointLightRanges{};
            bool mShowSpotLightRanges{};
            bool mCameraLightVolumesSelectedOnly{ true };

            // Transform gizmos.
            bool mShowGizmos{ true };
            bool mShowGizmosInPlayMode{ true };
            /** Offers the universal gizmo ( move, rotate and scale handles at once ) in the toolbar and on Ctrl+4. */
            bool mAllowUniversalGizmo{ true };

            // Overlays.
            bool mShowGrid{ true };
            bool mShowBounds{};
            /** Every audio listener's directions and sounds; a selected one always shows them. */
            bool mShowAudioListeners{};
            bool mShowAudioListenerNames{ true };
            /** Where can be walked and everybody's way; a selected surface or agent always shows its own. */
            bool mShowNavigation{};
            graphics::WindDebugView mWindDebugView{ graphics::WindDebugView::eDisabled };

            // How the selection is shown and picked.
            bool mShowSelectedWireframe{};
            graphics::ArmatureDebugMode mArmatureDebugMode{ graphics::ArmatureDebugMode::eDisabled };
            bool mSelectRoot{};

            /** The editor view keeps one EV100 instead of the main camera's exposure: for placing lights. */
            bool mFixedExposure{};
            core::f32 mFixedEv{ 15.0f };

            /** Reads the light under the mouse. */
            bool mLightMeter{};

            /** Over what a camera shows, in the Game panel and while the viewport looks through one. */
            PictureGuides mGuides{};

            core::f32 mLineWidth{ 1.0f };
            /** Ctrl's steps for the gizmo and G, R, S. */
            TransformSnap mSnap{};
            /** They count without Ctrl, which then lets go of them. */
            bool mSnapsAlways{};

            /** In the Editor Camera panel. */
            LensPicture mLensPicture{ LensPicture::eFocalLengths };
        } mViewSettings{};

        /** How the Scene view draws its grid and the selection; each project has its own. */
        SceneViewStyle mSceneViewStyle{};

        /** Which buttons the toolbar has. */
        struct ToolbarSettings {
            // Files.
            bool mSave{ true };
            bool mOpen{ true };

            // Panels.
            bool mGame{ true };
            bool mRenderer{ true };
            bool mStats{ true };
            bool mPreferences{ true };
            bool mAssistant{ false };

            // Playback.
            bool mPlay{ true };
            bool mSimulate{ true };
            bool mStop{ true };
        } mToolbarSettings{};

        /** How the script editor shows its text. */
        struct ScriptEditorSettings {
            static constexpr core::f32 kMinimumTextScale{ 0.6f };
            static constexpr core::f32 kMaximumTextScale{ 2.0f };

            bool mMinimap{};
            bool mWordWrap{};
            bool mWhitespace{};
            bool mLineFolding{ true };

            core::f32 mTextScale{ 1.0f };
            imgui::TextEditorPalette mPalette{};
        } mScriptEditorSettings{};

        /** How scripts are debugged ( EditorDebugging ). */
        struct DebuggerSettings {
            static constexpr core::u16 kDefaultPort{ 4712 };

            bool mStopsAtErrors{ true };
            bool mServesEditors{}; /**< VS Code and others may connect ( Preferences > Script editor ) */
            core::u16 mPort{ kDefaultPort };
        } mDebuggerSettings{};

        /** The call whose variables are shown while a script stands still, the innermost first. */
        core::usize mDebuggedCall{};

        /** How agents may use the editor through its MCP server ( Preferences › Assistant ). */
        mcp::McpSettings mMcpSettings{};

        /** How large each project's cache may get; zero for no limit ( Preferences > Cache ). */
        static constexpr core::u32 kDefaultCacheLimitGigabytes{ 20 };
        core::u32 mCacheLimitGigabytes{ kDefaultCacheLimitGigabytes };

        /** What making clusters may take of the main memory; zero for a share of what is free ( Preferences > Cache ). */
        core::u32 mImportMemoryGigabytes{};

        /** What happens with files that are dropped from outside ( Preferences > Storage ). */
        FileDropAnswer mFileDropAnswer{ FileDropAnswer::eAsk };

        /** Where finished players for other systems are, for exporting games ( project::FindExportPlayer ). */
        eastl::array<filesystem::Path, project::kExportSystemCount> mPlayerFolders{};
        ProjectApiAnswer mProjectApiAnswer{ ProjectApiAnswer::eAsk };

        /** Opening a script goes to the Script workspace ( Preferences > Script editor ). */
        bool mOpensScriptWorkspace{};

        /** The Scene view is for flat games: it looks along Z, and tools for landscapes aren't offered. Set by EditorLayouts. */
        bool mIsFlatWorkspace{};

        /** Saves the project from time to time ( Preferences > Storage ). */
        struct AutoSaveSettings {
            bool mIsEnabled{};
            core::f32 mMinutes{ 5.0f };

            static constexpr core::f32 kFewestMinutes{ 1.0f };
            static constexpr core::f32 kMostMinutes{ 60.0f };
        };

        AutoSaveSettings mAutoSave{};

        /** Whether notices show in the corner for a moment; the bell lists them either way. */
        bool mShowsNotices{ true };

        /** What textures may take in graphics memory ( Preferences > Project assets ). */
        asset::ResidencySettings mTextureResidency{};

        bool mShowStatusDateTime{ true };

        static constexpr core::float4 kDefaultHeaderGradientColor{
            16.0f / 255.0f,
            17.0f / 255.0f,
            18.0f / 255.0f,
            140.0f / 255.0f
        };

        core::float4 mHeaderGradientColor{ kDefaultHeaderGradientColor };

        /** The terrain last selected or painted on; the tools ask GetCurrentTerrain. */
        core::u64 mCurrentTerrainID{};
        TerrainToolState mTerrainTool{};
        TerrainGesture mTerrainGesture{};

        /** The tile map last selected; the tools ask GetCurrentTilemap. */
        core::u64 mCurrentTilemapID{};
        TileToolState mTileTool{};
        TileGesture mTileGesture{};

        /** The canvas last selected, and its element that the Canvas Editor and the Inspector show. */
        core::u64 mCurrentCanvasID{};
        graphics::CanvasElementId mCanvasElement{};

        /** The undo history of the editor: scene, assets, settings and files. */
        UndoHistory mUndo{};

        /** The prefab that is open alone instead of the scene ( EditorPrefabStage ). */
        struct OpenPrefab {
            core::u64 mRoot{}; /**< 0 when none is */
            filesystem::Path mFile{};
            eastl::string mName{};
            eastl::string mBack{}; /**< the prefab it was opened from; empty for the scene */

            /** Actors that are only there to see it, and aren't shown in lists. */
            ankerl::unordered_dense::set<core::u64> mSurroundings{};

            bool mWantsBack{};
            bool mWantsSave{};

            MKT_NODISCARD auto IsOpen() const -> bool { return mRoot != 0; }
        };

        OpenPrefab mOpenPrefab{};

        /** Placed prefabs of the scene, which follow their files. */
        PrefabEditing mPlacedPrefabs{};

        /** Edits in the Inspector, for the other selected actors. */
        ActorMultiEdit mMultiEdit{};

        /** That of the panel with the focus if it has one of its own: undo and redo go there then. */
        UndoHistory *mFocusedUndo{};

        bool mHasProject{};
        bool mHasUnsavedChanges{};
        bool mSavedSceneCompression{};

        /** The scene viewer's read-only workspace: nothing is saved and assets aren't edited ( SceneViewer.hh ). */
        bool mViewerMode{};
        bool mRuntimeActive{};
        bool mCenterPivot{ true };
        bool mTransformChildren{ true };
        bool mTransformEditRejected{};

        filesystem::Path mExternalEditor{};
        filesystem::Path mScriptSolution{};
        filesystem::Path mScriptProject{};

        // Both the Content Browser and entity inspector select this asset for
        // the shared material graph workspace. Its resource is edited and saved directly.
        core::Ref<asset::Material> mEditMaterial{};
        /** The sequence that is open in the Sequencer, as it shows in the scene. */
        SequencePreview mSequencePreview{};
        /** The camera the viewport looks through, if it does. */
        CameraPilot mCameraPilot{};
        /** A key the Inspector asks the Sequencer for. */
        EditorRequest<SequenceKeyRequest> mSequenceKey{};
        /** Whether a sequence is open that can take keys. */
        bool mTakesSequenceKeys{};

        EditorOpenRequests mOpen{};
        EditorCommands mCommands{};

        /** Only the file identity is shared; the Audio panel owns its playback device and listener. */
        AnimationAssignments mAnimationAssignments{};


        scene::World *mActiveScene{};
        filesystem::Path mActiveScenePath{};
        scene::Actor *mSelectedEntity{};
        core::u64 mSelectedEntityID{};
        eastl::vector<core::u64> mSelectedEntityIDs{};

        /** The decal awaiting "Place on surface": the viewport moves it to the next surface clicked. */
        core::u64 mDecalPlacementID{};

        /** The camera waiting for its focus: the next surface clicked in the viewport is in focus. */
        core::u64 mFocusPickID{};

        /**
         * Model roots placed in the editor, until their materials are checked for duplicates
         * ( MaterialMergePrompt ).
         */
        eastl::vector<core::u64> mPlacedModels{};

        /** Shown while an asset is dragged over the scene, zero without one. Not yet a part of it, so saving and Play wait. */
        core::u64 mDraggedActor{};

        scene::SceneCamera *mActiveCamera{};
        const scene::SceneCamera *mGameCamera{};

        /**
         * A sequence render ( SequenceRenderPanel ) steps the world itself: while it runs, the active
         * scene advances by mSequenceStep once ( a frame at the sequence's rate ) and holds still
         * otherwise, so each frame's samples see one moment.
         */
        bool mSequenceStepping{};
        core::f32 mSequenceStep{};
        bool mScenePreviewRequested{};
        bool mGamePreviewRequested{};

        /**
         * The renderer info overlay, in the Scene viewport and the Game preview ( Viewport view
         * settings, Renderer panel > Renderer statistics ).
         */
        bool mShowRendererInfo{};
        bool mShowsPhysicsInGame{ true }; /**< the physics debug view in the Game panel, too, while a game runs */
        graphics::OverlayCorner mRendererInfoCorner{ graphics::OverlayCorner::eBottomRight };

        /** The GPU overlay, in the same places. */
        graphics::GpuOverlayDetail mGpuOverlay{ graphics::GpuOverlayDetail::eOff };
        graphics::OverlayCorner mGpuOverlayCorner{ graphics::OverlayCorner::eBottomLeft };

        /** Maximized viewports stay within the editor chrome and keep their docked windows intact. */
        ScreenPresentTarget mScreenPresentTarget{ ScreenPresentTarget::ePanels };
        ViewportInfo mMaximizedViewport{};

        /** One view fills the screen, without panels, menus and tools ( EditorChrome::ToggleImmersive ). */
        bool mIsImmersive{};
        ScreenPresentTarget mLastView{ ScreenPresentTarget::eScene }; /**< the one that had the focus last */

        core::float2 mGamePreviewSize{ 1920.0f, 1080.0f };

        /** Playing with several players: the first one's world is the active scene. */
        PlayOptions mPlayOptions{};
        eastl::vector<eastl::unique_ptr<PlayGuest>> mPlayGuests{};

        /** Whose keyboard and ears these are: 0 is the first player, the guests follow. */
        core::u32 mPlayedView{};

        scene::SceneCamera *mEditorCamera{};
        graphics::ISceneRenderer *mGameRenderer{};
        graphics::ISceneRenderer *mEditorRenderer{};
        ThumbnailRenderer *mThumbnailRenderer{};
        graphics::ImpostorBaker *mImpostorBaker{};
        /** Imported plants that wait for their pictures ( asset::ImpostorSettings::mBakesOnImport ). */
        eastl::vector<asset::AssetHandle<asset::Model>> mImpostorQueue{};
        GrovePictures mGrovePictures{};
        /** Changes when import settings of models were saved for several at once. */
        core::u64 mImportSettingsRevision{};
        graphics::PhysicsDebugRendererSimple *mPhysicsDebugRendererSimple{};


        /** Image that will be used for presentation */
        rhi::TextureHandle mFinalComposition{};

        /**
         * Current desired resolution. If changed a resize on the final
         * composition should be performed.
         */
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        /** The prefab that is being edited. */
        struct Prefab {
            asset::AssetRef<asset::Model> mReference{};
            asset::AssetHandle<asset::Model> mRequest{};
        };

        /** Keep residency demands alive while the editor offers these prefabs. */
        ankerl::unordered_dense::map<PrefabModelType, Prefab> mPrefabs{};

        /** Upload meshes to my project */
        EditorUploadContext mUploadContext{};

        auto ValidateSelection() -> void;
        auto RefreshSelection() -> void;
        auto SelectEntity( scene::Actor *entity ) -> void;
        auto SelectEntities( const eastl::vector<core::u64> &ids, bool append = false ) -> void;

        /** Selects every actor of the scene. */
        auto SelectAll() -> void;

        /** Chooses the terrain that the Landscape tools edit. Selecting a terrain does so too. */
        auto SetCurrentTerrain( const scene::Actor &terrain ) -> void;

        /** The terrain that the Landscape tools edit: the last one chosen, or the scene's first. Null without any. */
        MKT_NODISCARD auto GetCurrentTerrain() const -> scene::Actor *;

        /** The tile map to paint on: the one last selected, or else the scene's first. */
        MKT_NODISCARD auto GetCurrentTilemap() const -> scene::Actor *;

        /** The canvas to edit: the one last selected, or else the scene's first. */
        MKT_NODISCARD auto GetCurrentCanvas() const -> scene::Actor *;

        MKT_NODISCARD auto HasWorkspace() const -> bool;

        /** The history that undo and redo go to now. */
        MKT_NODISCARD auto GetFocusedUndo() -> UndoHistory &;

        /** Gets resident prefab geometry without waiting for streaming.
         * @param model Built-in prefab to look up.
         * @return Loaded model, or an empty handle while unavailable.
         */
        MKT_NODISCARD auto GetPrefab( PrefabModelType model ) -> asset::ModelHandle;

        /** Gets prefab geometry, importing it now when streaming has not made it resident.
         *
         * For code that cannot wait a frame: a texture compression change drops the streamed
         * copy, and a new project builds its starter scene right after one.
         * @param model Built-in prefab to load.
         * @return The model, or an empty handle when its file cannot be imported.
         */
        MKT_NODISCARD auto LoadPrefabNow( PrefabModelType model ) -> asset::ModelHandle;

        /** Gets the asset identity for deferred scene creation.
         * @param model Registered built-in prefab to look up.
         * @return Reference valid even before the model finishes loading.
         */
        MKT_NODISCARD auto GetPrefabReference( PrefabModelType model ) const -> asset::AssetRef<asset::Model>;

        /** Requests unloaded prefabs and renews demands after cache invalidation. */
        auto UpdatePrefabs() -> void;
    };

    /** An actor and every actor below it. */
    MKT_NODISCARD auto CollectActorTree( const scene::World &world, core::u64 root ) -> eastl::vector<core::u64>;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_EDITOR_STATE_HH
