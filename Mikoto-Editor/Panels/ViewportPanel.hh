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

#ifndef MIKOTO_PANELS_VIEWPORT_PANEL_HH
#define MIKOTO_PANELS_VIEWPORT_PANEL_HH

#include <imgui.h>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Application/EditorIcons.hh>
#include <Application/ModalTransform.hh>
#include <Application/SceneUndo.hh>
#include <Application/SurfacePick.hh>
#include <Application/TerrainPaths.hh>
#include <Application/Toolbar.hh>
#include <Application/ViewReadouts.hh>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetMaterial.hh>
#include <Assets/AssetModel.hh>
#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Panels/Panel.hh>

#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/World.hh>

namespace mikoto::editor {

    class SettingsForm;
    struct EditorState;

    /** What the Viewport panel is made with. */
    struct ViewportPanelCreateInfo {
        EditorState *mState{};

        core::u32 mInstanceId{ 1 };
        renderer::rhi::IGpuDevice *mGpuDevice{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene as the editor's camera sees it, with gizmos, picking and tools. */
    class ViewportPanel final : public Panel {
    public:
        /** The window of the view while it fills the editor. */
        static constexpr core::cstr kMaximizedWindow{ "##MaximizedScene" };

        explicit ViewportPanel( const ViewportPanelCreateInfo &createInfo );

        /** The place in the scene that shows at a point of the desktop, for putting something there ( FindPlace ). */
        MKT_NODISCARD auto FindPlaceAt( const core::float2 &point ) const -> core::double3;

        /** The same for the middle of the picture. */
        MKT_NODISCARD auto FindPlaceInView() const -> core::double3;

        auto OnRender( float ts ) -> void override;

        auto SuspendInput() -> void;

        auto CancelPicking() -> void;

        auto SetGizmoType( imgui::GizmoType type ) -> void;
        auto SetGizmoMode( imgui::GizmoMode mode ) -> void;
        auto SetTexture( renderer::rhi::TextureHandle texture ) -> void;

        auto SetEnableUtilityOverlay( bool enable ) -> void;
        auto SetEnablePerformanceOverlay( bool enable ) -> void;

        // The view settings. The toolbars' menus and the preferences show the same ones.

        auto DrawToolbarSettings( SettingsForm &form ) -> void;

        /** What the view draws over the scene, and how one selects and moves things in it. */
        auto DrawSceneSettings( SettingsForm &form ) -> void;

        MKT_NODISCARD auto GetWidth() const -> float;
        MKT_NODISCARD auto GetHeight() const -> float;
        MKT_NODISCARD auto IsCameraNavigating() const -> bool;

        ~ViewportPanel() override;

    private:
        // [Internal types]
        enum class CursorTool : core::u8 {
            eSelect,
            ePan,
            eGrabSoftBody,
            eLandscape,
            eTiles
        };

        enum class RightMouseGesture : core::u8 {
            eIdle,
            ePendingClick,
            eNavigate
        };

        // A point of a terrain, in metres of its own space.
        struct TerrainHit {
            scene::Actor *mTerrain{};
            core::float2 mPosition{};
        };

        struct CachedMeshBounds {
            // The mesh and pose the bounds belong to.
            asset::ModelHandle mModel;
            core::usize mMeshIndex{};
            core::float4x4 mTransform{ 1.0f };

            math::GizmoBounds mBounds;

            eastl::vector<core::float4x4> mPose{};
            bool mPosed{};

            // The last frame that used them, for eviction.
            core::u64 mFrame{};
        };

        struct SoftBodyDrag {
            scene::WorldHandle mScene{};
            entt::entity mEntity{ entt::null };
            core::u32 mParticle{};
            core::f32 mDepth{};
            core::float3 mOffset{};
        };

        // A vertex snap drag: the actor, its gizmo frame and grabbed vertex at the start.
        struct VertexSnapDrag {
            core::u64 mActor{};
            core::float4x4 mStart{ 1.0f };
            core::float3 mCenter{};
            core::float3 mVertex{};
        };

        // The volumes with face handles in the scene view.
        enum class HandleVolume {
            eDecal,
            eProbeInfluence,
            eProbeProxy,
            eProbeVolume,
            eFog,
            eSmoke,
            eWeather,
            eNavigation,
        };

        // A volume with handles: a box of full size mSize in the frame mWorld, or a sphere's cube.
        struct BoxHandles {
            scene::Actor *mActor{};
            HandleVolume mVolume{};
            core::float4x4 mWorld{ 1.0f };
            core::float3 mSize{};
            bool mSphere{};
        };

        // A dragged face ( -1 none ), and the volume where the drag began.
        struct BoxHandleDrag {
            core::u64 mActor{};
            core::i32 mFace{ -1 };
            core::f32 mGrab{};// the mouse's position along the face axis at the start
            BoxHandles mStart{};
            core::float3 mCapture{};// a probe's capture point in the world, which stays
        };

        // The path of the selected actor: a cloud's, or a spline.
        // Where the wind and the swell of the selected water go.
        struct WaterArrows {
            /** A handle that turns the wind or the swell of a sea. */
            struct Arrow {
                core::float3 mTip{};
                core::cstr mKey{};
                bool mIsSwell{};
            };

            scene::Actor *mActor{};
            core::float3 mOrigin{};
            eastl::fixed_vector<Arrow, 2, false> mArrows{};
        };

        struct EditedPath {
            scene::Actor *mActor{};
            eastl::vector<scene::SplinePoint> mPoints{};
            bool mIsSpline{};
            bool mIsClosed{};
            bool mCanGrow{ true };
        };

        // A point of the path, or the middle of the stretch after it, where a new point goes.
        struct PathHandle {
            core::i32 mPoint{ -1 };
            bool mInsert{};
        };

    private:
        // [Internal usage]
        auto DrawOrientationAxis() -> void;

        auto AddEntityWithModel( const asset::AssetRef<asset::Model> &model, scene::Actor *root ) -> void;

        auto DrawFinalImage() -> void;
        auto DrawBoxHandles() -> void;
        auto DrawPath() -> void;
        auto DrawWaterArrows() -> void;
        auto DrawDecalBoxes() -> void;
        auto DrawCameraFrustum() -> void;
        /** Which camera the view looks through, and the way out of it. */
        auto DrawPilotBar() -> void;
        auto DrawPrefabBar() -> void;
        auto DrawReflectionProbeVolumes() -> void;
        auto DrawClipSpaceLine( ImDrawList &draw, core::float4 a, core::float4 b, ImU32 color, core::f32 width ) const -> void;

        auto PlaceDecal( scene::Actor &actor, const SurfaceHit &hit ) -> void;

        auto UpdatePicking() -> void;

        /** Moves the view with the left button: what was under the mouse when it went down stays there. */
        auto UpdatePan() -> void;
        /** How far in front of the camera the surface under the mouse is. */
        MKT_NODISCARD auto FindPanDepth() const -> core::f32;
        auto UpdateCursorTool() -> void;
        auto UpdateTerrainTool() -> void;
        auto UpdateTileTool() -> void;

        /** The cell of a tile map under the mouse; none where the mouse isn't over its plane. */
        MKT_NODISCARD auto FindTileUnderMouse( const scene::Actor &tilemap ) const -> eastl::optional<core::int2>;
        auto DrawTileCursor( const scene::Actor &tilemap, const core::int2 &cell, bool isErasing ) const -> void;
        auto ReleaseTileStroke() -> void;

        /** The nearest terrain under the mouse, or @p only when it is there. */
        MKT_NODISCARD auto FindTerrainUnderMouse( const scene::Actor *only ) const -> eastl::optional<TerrainHit>;


        /** Draws where the terrain brush works: its rings, its mask, or a ramp's edges. */
        auto DrawTerrainBrush( scene::Actor &terrain, const core::float2 &position ) -> void;
        auto UpdateTextureDrop() -> void;
        auto ApplyPickingResult() -> void;

        /** Asks for the actor under a click, or the next one behind it when the last click was here too. */
        MKT_NODISCARD auto RequestStackedPick( const renderer::ReadPixelViewportInfo &viewport ) -> bool;

        /** Remembers what a click hit; a click past the last actor starts over from the front.
         * @return False when the result is not final: the front was asked for again. */
        MKT_NODISCARD auto UpdatePickStack( core::u32 hit ) -> bool;
        auto UpdateSoftBodyTool() -> void;
        auto UpdateMaterialDrop() -> void;
        auto UpdateManipulation() -> void;
        auto ReleaseSoftBodyGrab() -> void;
        auto UpdateAnimationDrop() -> void;
        auto ReleaseTerrainStroke() -> void;
        auto UpdateSceneContextMenu() -> void;

        // The wheel moves the camera; with the right button held, it changes how fast the keys move it.
        auto UpdateCameraWheel() -> void;
        auto SetCursorTool( CursorTool tool ) -> void;
        auto DropDecal( const filesystem::Path &asset ) -> void;
        auto AcceptAssetDrop() -> void;
        auto DrawDropMarker() -> void;
        auto DrawSoftBodyVertices( entt::entity hovered, core::u32 hoveredParticle ) -> void;

        // The toolbars over the scene, or the vertical tools of the classic layout.
        auto DrawToolbars() -> void;
        auto AddTileTool( Toolbar &toolbar ) -> void;
        auto DrawClassicTools( const ImVec2 &defaultPosition ) -> void;
        auto DrawClassicViewSettings( core::f32 top ) -> void;
        auto DrawToolbar( core::cstr dragId, const Toolbar &toolbar, bool compact, const ImVec2 &defaultPosition, ImVec2 &offset ) -> void;

        /** Whether the left button selects or moves the view. */
        auto AddPointerTools( Toolbar &toolbar ) -> void;

        auto ToggleProjection() -> void;
        auto ToggleCursorTool( CursorTool tool ) -> void;

        // The view settings, all of them or one group. The toolbars' arrows open single groups.
        auto DrawViewSettings() -> void;
        auto DrawAspectRatios() -> void;
        auto DrawSettingsMenu( core::cstr nameKey, void ( ViewportPanel::*draw )( SettingsForm & ) ) -> void;
        auto DrawSnapSettings( SettingsForm &form ) -> void;
        auto DrawOverlaySettings( SettingsForm &form ) -> void;
        auto DrawPhysicsSettings( SettingsForm &form ) -> void;
        auto DrawSelectionSettings( SettingsForm &form ) -> void;
        auto DrawSimulationSettings( SettingsForm &form ) -> void;
        auto DrawCameraLightSettings( SettingsForm &form ) -> void;

        MKT_NODISCARD auto IsOrthographic() const -> bool;
        /** Ctrl is held, or it isn't while the steps always count. */
        MKT_NODISCARD auto IsSnapping() const -> bool;
        MKT_NODISCARD auto GetPivotTooltipKey() const -> core::cstr;
        MKT_NODISCARD auto GetViewTools() -> Toolbar;

        // The tools both layouts share.
        auto AddGridTool( Toolbar &toolbar ) -> void;
        auto AddTransformTools( Toolbar &toolbar ) -> void;
        auto AddProjectionTool( Toolbar &toolbar ) -> void;
        /** What has no use in a flat game. */
        auto AddSpatialTools( Toolbar &toolbar ) -> void;
        auto AddViewSettingsTool( Toolbar &toolbar ) -> void;

        /** The landscape tool's own toolbar: tool, brush, falloff and the numbers that change most. */
        auto DrawTerrainToolbar() -> void;
        auto DrawSceneAnnotations() -> void;
        /** Tells what each arrow and line of the audio listener view is. */
        auto DrawAudioListenerNames() -> void;

        /** The panels of numbers over the picture: light meter, depth of field, vehicle. */
        auto DrawReadouts() -> void;
        /** The surface under the mouse, for the depth of field view. */
        MKT_NODISCARD auto FindFocusPoint() const -> eastl::optional<FocusPoint>;
        auto DrawActorIcon( const scene::Actor &actor, ImVec2 center ) -> void;
        auto DrawSceneButtonsOverlay() -> void;
        auto DrawPerformanceOverlay( bool showOnlyFps ) -> void;
        auto DragToolbar( core::cstr id, const ImVec2 &minimum, const ImVec2 &size, ImVec2 &offset ) -> void;
        auto DrawToolbarBackground( const ImVec2 &defaultPosition, const ImVec2 &size, ImVec2 &offset ) -> ImVec2;

        auto BlankSpacePopupMenu() -> void;
        auto OnEntityRightClickMenu() -> void;

        auto DrawManipulationGizmos() -> void;

        /** Blender's G, R and S on @p actor, whose gizmo frame is @p frame; true while one runs,
         * in place of the gizmo. */
        auto UpdateModalTransform( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter,
            const core::float4x4 &parentWorld, bool screenText, const math::GizmoBounds &pivotBounds ) -> bool;

        /** V held: the selection's vertex nearest the mouse is marked, and dragging it puts it on
         * the nearest vertex of the mesh under the cursor ( Unity's vertex snapping ). True while V
         * is held over the scene, in place of the gizmo. */
        auto UpdateVertexSnap( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld,
            bool screenText ) -> bool;

        /** End: @p actor dropped onto what is below its pivot, its box ( @p pivotBounds, about the
         * pivot ) resting there, as Unreal's End does. */
        auto DropToSurface( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld,
            const math::GizmoBounds &pivotBounds ) -> void;

        /** Writes an edited gizmo frame back to @p actor's local transform. */
        auto ApplyGizmoFrame( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld ) -> void;

        // One undo step per gizmo drag or modal transform: the pose at the start, recorded on
        // release under @p labelKey ( "undo_move", "undo_rotate"... ).
        auto BeginGizmoUndo( core::u64 id, bool screenText, core::cstr labelKey ) -> void;
        auto CommitGizmoUndo() -> void;

        /** The world-space ray under the mouse; false without a camera or image. Its length reaches the far plane. */
        MKT_NODISCARD auto GetCursorRay( core::float3 &origin, core::float3 &direction ) const -> bool;
        MKT_NODISCARD auto GetScreenRay( const core::float2 &point, core::float3 &origin, core::float3 &direction ) const -> bool;
        MKT_NODISCARD auto UpdateDecalPlacement() -> bool;
        MKT_NODISCARD auto UpdateFocusPick() -> bool;

        /** Dragging a face handle of the selected decal's or reflection probe's volume; true while
         * hovering or dragging one, so the click does not also select. */
        MKT_NODISCARD auto UpdateBoxHandles() -> bool;

        /** The volume whose faces can be dragged: the only selected actor's. A probe shows its
         * influence, or its proxy while kProxyHandlesKey is held. */
        MKT_NODISCARD auto FindBoxHandles() const -> eastl::optional<BoxHandles>;

        /** The points of the selected actor's path: drag one to move it over the ground, or with Shift up
         * and down, drag the middle of a stretch to add one there, Ctrl+click one to remove it. True
         * while hovering or dragging one, so the click does not also select. */
        MKT_NODISCARD auto UpdatePath() -> bool;

        /** Turns the wind or the swell of the selected water with the tip of its arrow; true while one is held. */
        MKT_NODISCARD auto UpdateWaterArrows() -> bool;
        MKT_NODISCARD auto FindWaterArrows() const -> eastl::optional<WaterArrows>;

        /** The path of the only selected actor, when it has one. */
        MKT_NODISCARD auto FindPath() const -> eastl::optional<EditedPath>;
        static auto SetPath( const EditedPath &path ) -> void;

        /** Where a new point after @p point goes. */
        MKT_NODISCARD static auto GetPathMiddle( const EditedPath &path, core::usize point ) -> scene::SplinePoint;

        /** Where the mouse drags a point to, in world space. */
        MKT_NODISCARD auto GetPathTarget( const EditedPath &path, const core::float3 &position ) const -> eastl::optional<core::float3>;

        /** A world position on screen; none behind the camera. */
        MKT_NODISCARD auto GetScreenPosition( const core::float3 &world ) const -> eastl::optional<ImVec2>;

        /** Where a face's handle is on screen; none behind the camera. */
        MKT_NODISCARD auto GetHandlePosition( const BoxHandles &handles, core::i32 face ) const -> eastl::optional<ImVec2>;

        MKT_NODISCARD auto GetModalTransformView() const -> ModalTransformView;

        MKT_NODISCARD auto IsDisplayTextureValid() const -> bool;

    private:
        EditorState *mEditorState{};
        renderer::rhi::IGpuDevice *mGpuDevice{};

        core::u32 mInstanceId{ 1 };

        renderer::rhi::TextureHandle mColorImage{};
        IconSet mIcons;

        core::f32 mViewportWidth{ 1920 };
        core::f32 mViewportHeight{ 1080 };
        core::f32 mAspectRatio{};// Zero fills the panel; fixed ratios fit inside it.
        ViewportInfo mContentViewport{};

        ImGuiViewport *mPanelViewport{};
        ImVec2 mStartWindowPos{ 0.0f, 0.0f };
        ImVec2 mStartCursorPos{ 0.0f, 0.0f };

        // Where something dragged over the view would land, and what the last look for it found.
        eastl::optional<core::double3> mDropPlace{};
        eastl::optional<core::double3> mDropPlaceBefore{};
        bool mIsDropShown{}; /**< itself, in the scene */
        ImVec2 mStartWindowSize{ 0.0f, 0.0f };

        bool mEnableUtilityOverlay{ true };
        bool mShowFrameTime{};
        core::f32 mToolbarsBottom{};// where free space begins below them, from the top of the picture
        ImVec2 mTransformToolbarOffset{};
        ImVec2 mViewToolbarOffset{};
        ImVec2 mClassicToolbarOffset{};

        eastl::optional<core::float2> mLightMeterPoint{}; // Where the light meter looks: under the mouse, or where it last was.

        bool mSceneImageHovered{};
        bool mPickingBlockedByOverlay{};
        bool mOrientationDragged{};

        ImGuiID mTileInputID{};
        ImGuiID mTerrainBrushInputID{};
        ImVec2 mTerrainToolbarOffset{};
        TerrainPathWatch mTerrainPathWatch{};
        CursorTool mCursorTool{ CursorTool::eSelect };
        eastl::optional<core::f32> mPanDepth{}; /**< Of what the mouse holds; none while the view isn't dragged. */
        SoftBodyDrag mSoftBodyDrag{};

        imgui::GizmoType mGizmoType{ imgui::GizmoType::eTranslation };
        bool mUniversalRotating{};// The universal gizmo's held handle is its rotation ring.
        bool mUniversalScaling{}; // or its scale handles.

        imgui::GizmoMode mGizmoMode{ imgui::GizmoMode::eLocal };

        // The drag in progress.
        bool mDraggingGizmo{};
        core::float3 mGizmoDragCenter{};
        core::float3 mGizmoDragStart{};// the pivot where the drag began, for snapping moves to the grid
        core::RevisionTracked::Revision mGizmoDragRevision{};

        // G, R or S running on mModalActor, about its local pivot; ImGui's frame of its last
        // update, so a transform the viewport stopped updating ends. A right click that cancels
        // it keeps the camera still until the button is up.
        ModalTransform mModalTransform{};
        core::u64 mModalActor{};
        core::float3 mModalCenter{};
        core::i32 mModalFrame{};
        bool mModalHoldsRightMouse{};

        eastl::optional<VertexSnapDrag> mVertexSnap{};

        // The drag being recorded: the actor, its local pose and its children's at the start.
        // Screen-space text moves its text placement instead, so it is captured whole.
        core::u64 mGizmoUndoActor{};
        core::cstr mGizmoUndoLabel{ "undo_transform" };
        eastl::vector<eastl::pair<core::u64, core::float4x4>> mGizmoUndoPoses{};
        eastl::optional<ActorSnapshot> mGizmoUndoText{};

        core::i32 mBoxHandleHovered{ -1 };
        BoxHandleDrag mBoxHandleDrag{};

        PathHandle mPathHandleHovered{};
        core::u64 mPathDragActor{};
        core::i32 mPathDragPoint{ -1 };

        // The arrow of the selected water under the mouse, and the one that is dragged; -1 for none.
        core::i32 mWaterArrowHovered{ -1 };
        core::i32 mWaterArrowDragged{ -1 };

        ankerl::unordered_dense::map<core::u64, CachedMeshBounds> mGizmoMeshBounds{};
        const scene::World *mGizmoBoundsScene{};
        core::RevisionTracked::Revision mGizmoBoundsRevision{};
        core::u64 mGizmoBoundsFrame{};

        // The scene a pick was asked for, and its state then.
        const scene::World *mPickScene{};
        core::RevisionTracked::Revision mPickRevision{};

        // What the result is for.
        bool mPickParent{};
        bool mPickAppend{};
        bool mPickForContext{};
        bool mPickRectangle{};

        // Clicks on one spot step from the front actor to those behind it: the actors already
        // stepped through, and what has to stay as it was for the next click to go on.
        eastl::vector<core::u64> mPickStack{};
        renderer::ReadPixelViewportInfo mPickStackViewport{};
        core::float4x4 mPickStackView{ 1.0f };
        const scene::World *mPickStackScene{};
        core::RevisionTracked::Revision mPickStackRevision{};

        // Corners of a selection rectangle waiting to be read.
        renderer::ReadPixelViewportInfo mPendingRectangleFirst{};
        renderer::ReadPixelViewportInfo mPendingRectangleLast{};

        // Selection rectangle: its scene and corners.
        const scene::World *mBoxScene{};
        ImVec2 mBoxStart{};
        ImVec2 mBoxEnd{};

        float mBoxOpacity{};

        bool mBoxActive{};
        bool mBoxDragged{};
        bool mBoxAppend{};

        RightMouseGesture mRightMouseGesture{ RightMouseGesture::eIdle };

        // What the wheel changed last, and how long that still shows.
        bool mShowsOrbitDistance{};
        core::f32 mCameraMeterSeconds{};

        const scene::World *mRightClickScene{};
        const scene::World *mContextScene{};
        core::u64 mContextEntityID{};
        ImVec2 mContextPopupPosition{};
        bool mContextReady{};

        filesystem::Path mAnimationDropPath{};
        scene::WorldHandle mAnimationDropWorld{};
        renderer::ReadPixelViewportInfo mAnimationDropViewport{};
        bool mPickForAnimation{};

        // A texture dropped onto the viewport.
        filesystem::Path mTextureDropPath{};
        const scene::World *mTextureDropScene{};

        // The actor under it.
        core::u32 mTextureTargetID{};
        bool mTexturePickPending{};

        bool mPickForTexture{};
        bool mTextureDelivered{};

        bool mOpenTexturePopup{};

        // The dropped texture, loading.
        asset::AssetHandle<asset::Texture> mTextureRequest{};
        bool mTextureImported{};
        bool mTextureUnique{ true };

        // How it will be used.
        int mTextureUsage{};
        int mTextureMap{};
        core::float4 mTextureUv{ 1, 1, 0, 0 };

        eastl::string mTextureError{};

        // A material dropped onto the viewport.
        filesystem::Path mMaterialDropPath{};
        const scene::World *mMaterialDropScene{};

        asset::AssetHandle<asset::Material> mMaterialRequest{};
        renderer::ReadPixelViewportInfo mMaterialDropViewport{};

        // The actor under it.
        core::u32 mMaterialTargetID{};
        bool mMaterialPickPending{};

        bool mPickForMaterial{};
        bool mMaterialDelivered{};

        bool mOpenMaterialPopup{};
        bool mMaterialUnique{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_VIEWPORT_PANEL_HH
