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

#include <memory>

#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

// ImGui needs to go before ImGuizmo
#include <imgui.h>
#include <ImGuizmo.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Application/BehaviourFieldsEditor.hh>
#include <Application/DenoiserWidgets.hh>
#include <Application/EditorPaths.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>
#include <Application/ScenePlacement.hh>
#include <Application/SettingsForm.hh>
#include <Application/SkyProperties.hh>
#include <Application/SpriteInspector.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Prefab.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Engine/RuntimeConsole.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/AnimationAssignment.hh>
#include <Application/DecalInspector.hh>
#include <Application/SurfacePick.hh>
#include <Application/TerrainBrushInspector.hh>
#include <Application/TransformSnap.hh>
#include <Application/EditorState.hh>
#include <Application/LightMeterOverlay.hh>
#include <Application/CameraMeterOverlay.hh>
#include <Application/ViewReadouts.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Math/Math.hh>

#include <Memory/Allocator.hh>

#include <Panels/ComponentMenu.hh>
#include <Panels/SceneControls.hh>
#include <Panels/ViewportPanel.hh>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/RayCast.hh>

#include <Assets/SmokeClip.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Smoke/SmokeWorld.hh>
#include <Renderer/Core/AudioListenerView.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Component.hh>
#include <Scene/Actor.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

#include <Threading/TaskService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::imgui;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    struct OrientationMarker {
        core::float3 mAxis{};
        ImVec2 mPosition{};
        ImU32 mColor{};
        core::cstr mLabel{};
        core::cstr mViewName{};
        core::f32 mDepth{};
        core::f32 mRadius{};
        core::usize mOrder{};
        bool mPositive{};
    };


    // Overlay strokes: the camera frustum and the selected decals' boxes.
    // Opacities of theme colours drawn over the scene.
    static constexpr core::f32 kBoxFillOpacity{ 0.08f };
    static constexpr core::f32 kHiddenRingOpacity{ 0.55f };

    // The terrain brush's drawing on the ground: lines in short pieces, and its mask in cells.
    static constexpr core::u32 kTerrainRingSegments{ 96 };
    static constexpr core::u32 kTerrainLineSegments{ 24 };
    static constexpr core::u32 kTerrainMaskCells{ 40 };
    static constexpr core::f32 kFaintestMask{ 0.02f };
    static constexpr core::f32 kMaskOpacity{ 0.55f };

    // A press of [ or ] makes the brush this much smaller or larger.
    static constexpr core::f32 kBrushSizeStep{ 1.15f };

    // The terrain toolbar's lists and sliders, at the default font size.
    static constexpr core::f32 kTerrainChoiceWidth{ 118.0f };
    static constexpr core::f32 kTerrainNumberWidth{ 104.0f };
    static constexpr core::f32 kColliderLineOpacity{ 0.63f };

    // The size of an actor's icon in the scene, for the font's size.
    static constexpr core::f32 kSceneIconSize{ 2.1f };

    static constexpr core::f32 kOverlayShadowOpacity{ 0.27f };

    // The toolbars' distance from the viewport's edges and from each other, and what their arrows
    // open, at the default font size.
    static constexpr core::f32 kToolbarMargin{ 8.0f };
    static constexpr core::f32 kToolbarMenuWidth{ 340.0f };
    static constexpr core::f32 kViewSettingsWidth{ 460.0f };

    static constexpr core::f32 kOverlayLineWidth{ 2.0f };
    // A decal box's arrowhead, as a share of the box, and its smallest edge.
    static constexpr core::f32 kArrowHead{ 0.15f };
    static constexpr core::f32 kMinBoxSize{ 1e-3f };
    // How far in front of the camera a decal dropped on empty space lands, in metres.
    static constexpr core::f32 kDecalDropDistance{ 5.0f };
    // Volume face handles: half the square's side and the pick radius, in pixels.
    static constexpr core::f32 kBoxHandleHalfSize{ 5.0f };
    static constexpr core::f32 kBoxHandlePickRadius{ 9.0f };
    // Cloud path handles: a point's radius and that of the smaller ones that add points, in pixels.
    static constexpr core::f32 kPathPointRadius{ 6.0f };

    // Names beside the end of a line, on a background so they read on any scene.
    static constexpr core::f32 kLineNameGap{ 4.0f };
    static constexpr core::f32 kLineNameRounding{ 3.0f };
    static constexpr ImVec2 kLineNamePadding{ 5.0f, 2.0f };

    // In the order of renderer::AudioListenerArrowType.
    static constexpr eastl::array<core::cstr, static_cast<core::usize>( renderer::AudioListenerArrowType::eCount )> kListenerArrowKeys{
        "audio_listener_arrow_forward",
        "audio_listener_arrow_up",
        "audio_listener_arrow_right",
        "audio_listener_arrow_velocity",
    };

    // The arrows of a water, as shares of the distance to the camera, and how far away they still show.
    static constexpr core::f32 kWaterArrowLength{ 0.18f };
    static constexpr core::f32 kWaterArrowHead{ 0.2f };// of the arrow's length
    static constexpr core::f32 kWaterArrowReach{ 5000.0f };
    static constexpr core::f32 kPathInsertRadius{ 4.0f };

    // A spline's curve: its opacity, and the lines between two points.
    static constexpr core::f32 kSplineOpacity{ 0.75f };
    static constexpr core::u32 kSplineSegments{ 12 };
    // A ray along the horizon meets the ground plane far away: points stay within this of the camera, metres.
    static constexpr core::f32 kPathReach{ 200000.0f };
    // Held, a reflection probe's handles are its proxy's instead of its influence's.
    static constexpr ImGuiKey kProxyHandlesKey{ ImGuiKey_P };
    // How far below its pivot End looks for something to drop the selection on, metres.
    static constexpr core::f32 kDropDistance{ 10000.0f };

    // Vertex snapping: the selection's vertex is the nearest one to the mouse anywhere on screen;
    // a target vertex counts within kVertexTargetRadius pixels of it. Markers are squares.
    static constexpr core::f32 kVertexSourceRadius{ 100000.0f };
    static constexpr core::f32 kVertexTargetRadius{ 48.0f };
    static constexpr core::f32 kVertexMarkerHalfSize{ 5.0f };
    static constexpr core::f32 kVertexMarkerThickness{ 2.0f };

    static auto DrawVertexMarker( ImDrawList &drawList, const core::float2 &point, ImU32 color ) -> void {
        drawList.AddRect( { point.x - kVertexMarkerHalfSize, point.y - kVertexMarkerHalfSize },
            { point.x + kVertexMarkerHalfSize, point.y + kVertexMarkerHalfSize }, color, 0.0f, 0, kVertexMarkerThickness );
    }

    // The undo labels of G, R and S, by ModalTransformKind.
    static constexpr eastl::array<core::cstr, 3> kModalUndoLabels{ "undo_move", "undo_rotate", "undo_scale" };

    // With Ctrl held, a dragged face snaps the box's extent along its axis to this step, in world units.
    static constexpr core::f32 kBoxHandleSnapStep{ 0.1f };
    // Below this, the face axis and the mouse ray are treated as parallel ( 1 - cos^2 of their angle ).
    static constexpr core::f32 kParallelEpsilon{ 1e-4f };
    static constexpr core::u32 kBoxFaceCount{ 6 };

    // A box's twelve edges between corners numbered by their x, z, y bits ( 1, 2, 4 ).
    static constexpr core::u32 kBoxEdges[12][2]{ { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
    // Reflection probe volumes: the influence ( which surfaces use it ), the projection shape and the capture point.
    static constexpr core::u32 kSphereSegments{ 48 };
    static constexpr core::f32 kCaptureMarkerSize{ 0.15f };// metres

    MKT_NODISCARD static auto IsViewportWidgetActive() -> bool {
        // An Inspector input releases focus later in the UI frame. It must not
        // consume the first click in the Scene viewport in the meantime.
        return ImGui::IsAnyItemActive() && ImGui::GetCurrentContext()->ActiveIdWindow == ImGui::GetCurrentWindow();
    }

    static auto BeginDropPropertyRow( core::cstr label ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( label );
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -1.0f );
    }

    // A shape the picture can keep in the panel; zero fills it.
    struct AspectPreset {
        core::cstr mName{};
        core::f32 mRatio{};
    };

    static constexpr eastl::array<AspectPreset, 6> kAspectPresets{ {
        { "", 0.0f },
        { "16:9", 16.0f / 9.0f },
        { "16:10", 16.0f / 10.0f },
        { "4:3", 4.0f / 3.0f },
        { "1:1", 1.0f },
        { "9:16", 9.0f / 16.0f },
    } };

    MKT_NODISCARD static auto GetAspectLabel( const core::f32 ratio ) -> eastl::string {
        for ( const auto &preset: kAspectPresets ) {
            if ( preset.mRatio != 0.0f && preset.mRatio == ratio ) {
                return preset.mName;
            }
        }

        return MKT_LOC( "viewport_toolbar_free_aspect" );
    }

    MKT_NODISCARD static auto GetGizmoType( imgui::GizmoType type ) -> ImGuizmo::OPERATION {
        MKT_BEGIN_PROFILER();

        switch ( type ) {
            case imgui::GizmoType::eTranslation:
                return ImGuizmo::OPERATION::TRANSLATE;
            case imgui::GizmoType::eRotation:
                return ImGuizmo::OPERATION::ROTATE;
            case imgui::GizmoType::eScale:
                return ImGuizmo::OPERATION::SCALE;
            case imgui::GizmoType::eUniversal:
                // Universal scale handles sit at the axis tips, clear of the move arrows.
                return ImGuizmo::OPERATION::UNIVERSAL;

            default:;
        }

        return ImGuizmo::OPERATION::TRANSLATE;
    }

    MKT_NODISCARD static auto GetGizmoMode( imgui::GizmoMode mode ) -> ImGuizmo::MODE {
        MKT_BEGIN_PROFILER();

        switch ( mode ) {
            case imgui::GizmoMode::eLocal:
                return ImGuizmo::MODE::LOCAL;
            case imgui::GizmoMode::eWorld:
                return ImGuizmo::MODE::WORLD;

            default:;
        }

        return ImGuizmo::MODE::LOCAL;
    }

    ViewportPanel::ViewportPanel( const ViewportPanelCreateInfo &createInfo )
        : Panel{ "Scene", "Panel", createInfo.mGroup, createInfo.mIsToggleable },
          mEditorState{ createInfo.mState },
          mInstanceId{ createInfo.mInstanceId },
          mGpuDevice{ createInfo.mGpuDevice },
          mIcons{ *createInfo.mGpuDevice, GetEditorPaths().mIcons / kViewportIcons } {
        const eastl::string icon{ imgui::GetStringFromUnicode( 58359 ) };
        mPanelHeaderName = imgui::widget::MakeIconTitle( icon.c_str(), mPanelName );

        ImGuizmo::Style& style{ ImGuizmo::GetStyle() };

        // Translation
        style.TranslationLineThickness = 5.0f;
        style.TranslationLineArrowSize = 13.0f;

        // Rotation
        style.RotationLineThickness = 3.0f;
        style.RotationOuterLineThickness = 4.0f;

        // Scale
        style.ScaleLineThickness = 4.0f;
        style.ScaleLineCircleSize = 7.0f;

        // Other
        style.CenterCircleSize = 7.0f;
        style.HatchedAxisLineThickness = 3.0f;

        ImGuizmo::SetGizmoSizeClipSpace( 0.100f );
    }

    // Every frame, so the gizmo follows a theme as it changes.
    static auto ApplyGizmoColors() -> void {
        auto &style{ ImGuizmo::GetStyle() };
        style.Colors[ImGuizmo::DIRECTION_X] = imgui::GetColor( imgui::ThemeColor::eAxisX );
        style.Colors[ImGuizmo::DIRECTION_Y] = imgui::GetColor( imgui::ThemeColor::eAxisY );
        style.Colors[ImGuizmo::DIRECTION_Z] = imgui::GetColor( imgui::ThemeColor::eAxisZ );
        style.Colors[ImGuizmo::SELECTION] = imgui::GetColor( imgui::ThemeColor::eGizmoActive );
    }

    auto ViewportPanel::OnRender( float ts ) -> void {
        MKT_BEGIN_PROFILER();

        ApplyGizmoColors();

        mContextReady = false;

        // Invalidate cached mesh bounds used to center the gizmo.
        if ( !mEditorState->mCenterPivot || mGizmoBoundsScene != mEditorState->mActiveScene || mGizmoBoundsRevision != mEditorState->GetRevision() ) {
            mGizmoMeshBounds.clear();
            mGizmoBoundsScene = mEditorState->mActiveScene;
            mGizmoBoundsRevision = mEditorState->GetRevision();
        }

        const bool maximized{ mEditorState->mScreenPresentTarget == ScreenPresentTarget::eScene };

        if ( !mPanelIsVisible && !maximized ) {
            SuspendInput();
            return;
        }

        ImGuiWindowFlags windowFlags{ ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse };

        if ( !maximized && mEditorState->mHasUnsavedChanges ) {
            // Native document decoration adds the dirty dot while preserving
            // the dock tab's stable ID and its normal close-button handling.
            windowFlags |= ImGuiWindowFlags_UnsavedDocument;
        }

        if ( maximized ) {
            const auto &bounds{ mEditorState->mMaximizedViewport };
            ImGui::SetNextWindowPos( { bounds.mX, bounds.mY } );
            ImGui::SetNextWindowSize( { glm::max( 1.0f, bounds.mWidth ), glm::max( 1.0f, bounds.mHeight ) } );
            ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
            ImGui::SetNextWindowDockID( 0 );
            windowFlags |= ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
        }

        if ( eastl::exchange( mTakesFocus, false ) ) {
            ImGui::SetNextWindowFocus();
        }

        // The picture reaches the window's edges. The bars, menus and tips over it keep the usual room.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( maximized ? kMaximizedWindow : GetHeaderName().data(),
            maximized ? nullptr : MKT_ADDRESSOF( mPanelIsVisible ), windowFlags ) };
        ImGui::PopStyleVar();

        if ( !isOpen ) {
            SuspendInput();
            ImGui::End();
            return;
        }

        if ( maximized && ImGui::IsWindowAppearing() ) {
            ImGui::SetWindowFocus();
        }

        // Save the original cursor position where ImGui was about to draw your UI layout.
        mStartCursorPos = ImGui::GetCursorPos();
        mStartWindowPos = ImGui::GetWindowPos();
        mPanelViewport = ImGui::GetWindowViewport();
        mStartWindowSize = ImGui::GetWindowSize();

        // Stretch an invisible element across the entire remaining content region of this window.
        // This acts as a "safety net" to catch mouse hover events over transparent areas.
        ImGui::Dummy( ImGui::GetContentRegionAvail() );

        mDropPlace.reset();

        if ( mEditorState->HasWorkspace() && !mEditorState->mRuntimeActive && ImGui::BeginDragDropTarget() ) {
            AcceptAssetDrop();

            if ( const auto *decalPayload{ ImGui::AcceptDragDropPayload( kDecalDragPayload ) };
                 decalPayload && decalPayload->Data && decalPayload->DataSize > 1 &&
                 core::as<core::cstr>( decalPayload->Data )[decalPayload->DataSize - 1] == '\0' ) {
                DropDecal( filesystem::Path{ core::as<core::cstr>( decalPayload->Data ) } );
            }

            // Scene/project payloads carry owned UTF-8 paths. Route opening
            // through EditorLayer so Save/Discard/Cancel retains the destination.
            const ImGuiPayload *scenePayload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_SCENE", ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) };
            const ImGuiPayload *projectPayload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_PROJECT", ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) };
            const ImGuiPayload *workspacePayload{ scenePayload ? scenePayload : projectPayload };

            if ( workspacePayload && workspacePayload->Data && workspacePayload->DataSize > 1 &&
                 core::as<core::cstr>( workspacePayload->Data )[workspacePayload->DataSize - 1] == '\0' ) {
                const filesystem::Path path{ eastl::string_view{ core::as<core::cstr>( workspacePayload->Data ), core::as<core::usize>( workspacePayload->DataSize - 1 ) } };

                if ( scenePayload && mEditorState->mCommands.mOpenScene ) {
                    mEditorState->mCommands.mOpenScene( path );
                }
                else if ( projectPayload && mEditorState->mCommands.mOpenProject ) {
                    mEditorState->mCommands.mOpenProject( path );
                }
            }

            ImGui::EndDragDropTarget();
        }

        // Restore the cursor position back to the top-left starting point.
        // This ensures any overlay buttons, gizmos, or transformation tools drawn below
        // will render directly on top of the drop zone without being pushed down.
        ImGui::SetCursorPos( mStartCursorPos );

        mPanelIsFocused = ImGui::IsWindowFocused();

        if ( mPanelIsFocused ) {
            mEditorState->mLastView = ScreenPresentTarget::eScene;
        }

        mPanelIsHovered = ImGui::IsWindowHovered();

        ImVec2 viewportMin{ ImGui::GetItemRectMin() };
        ImVec2 viewportSize{ ImGui::GetContentRegionAvail() };

        mViewport = ViewportInfo{
            .mX = viewportMin.x,
            .mY = viewportMin.y,
            .mWidth = viewportSize.x,
            .mHeight = viewportSize.y
        };

        mContentViewport = mViewport;

        if ( mEditorState->mTerrainTool.mEnabled && mCursorTool != CursorTool::eLandscape ) {
            SetCursorTool( CursorTool::eLandscape );
        }

        if ( !mEditorState->mTerrainTool.mEnabled && mCursorTool == CursorTool::eLandscape ) {
            SetCursorTool( CursorTool::eSelect );
        }

        // The Tile Palette picks the tool.
        if ( mEditorState->mTileTool.mEnabled != ( mCursorTool == CursorTool::eTiles ) ) {
            SetCursorTool( mEditorState->mTileTool.mEnabled ? CursorTool::eTiles : CursorTool::eSelect );
        }

        DrawFinalImage();
        DrawDropMarker();

        mPickingBlockedByOverlay = false;

        if ( mEditorState->mViewSettings.mShowViewportControls && !mEditorState->mIsImmersive ) {
            DrawSceneButtonsOverlay();
        }

        if ( auto *renderer{ mEditorState->mEditorRenderer }; renderer && IsDisplayTextureValid() ) {
            mPickingBlockedByOverlay |= DrawDenoiserComparisonLine( *renderer, { mViewport.mX, mViewport.mY },
                { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight } );
        }

        DrawToolbars();

        // Hovering the toolbar or an overlay must not start viewport input.
        mPanelIsHovered = mSceneImageHovered && !mPickingBlockedByOverlay;

        if ( !mEditorState->mEditorRenderer || !mEditorState->mEditorRenderer->IsRenderAvailable() ) {
            SuspendInput();
            ImGui::SetCursorPos( { mStartCursorPos.x + 16.0f, mStartCursorPos.y + 16.0f } );
            ImGui::TextWrapped( MKT_LOC( "viewport_scene_rendering_is_unavailable_with_this_graphics_backend_you_can" ).c_str() );
            ImGui::End();
            return;
        }

        // ImGui disabled widgets do not block raw mouse or ImGuizmo input.
        if ( !mEditorState->HasWorkspace() ) {
            SuspendInput();
            ImGui::End();
            return;
        }

        ImGui::SetCursorPos( mStartCursorPos );

        if ( !mEditorState->mViewSettings.mLightMeter ) {
            mLightMeterPoint.reset();
        } else if ( mPanelIsHovered && mViewport.mWidth > 0.0f && mViewport.mHeight > 0.0f ) {
            const auto mouse{ ImGui::GetMousePos() };
            mLightMeterPoint = core::float2{ ( mouse.x - mViewport.mX ) / mViewport.mWidth, ( mouse.y - mViewport.mY ) / mViewport.mHeight };
        }

        EditRendererSettings( *mEditorState->mEditorRenderer, [this]( renderer::SceneRenderSettings &settings ) {
            settings.mView.mInfoOverlay = mEditorState->mShowRendererInfo;
            settings.mView.mInfoOverlayCorner = mEditorState->mRendererInfoCorner;
            settings.mView.mGpuOverlay = mEditorState->mGpuOverlay;
            settings.mView.mGpuOverlayCorner = mEditorState->mGpuOverlayCorner;
            settings.mView.mLightMeterPoint = mLightMeterPoint;
        } );

        DrawReadouts();

        if ( mEditorState->mShowRendererInfo && mEditorState->mEditorRenderer->GetType() == renderer::SceneRendererType::eCompatibility ) {
            DrawPerformanceOverlay( false );
        }

        if ( mEditorState->mIsFlatWorkspace && ( mCursorTool == CursorTool::eLandscape || mCursorTool == CursorTool::eGrabSoftBody ) ) {
            SetCursorTool( CursorTool::eSelect );
        }

        if ( mCursorTool == CursorTool::eLandscape ) {
            DrawTerrainToolbar();
        }

        if ( mEditorState->mActiveScene && !mEditorState->mActiveScene->IsPlaying() && !mEditorState->mActiveScene->IsSimulating() ) {
            mTerrainPathWatch.Update( *mEditorState->mActiveScene, ImGui::GetIO().DeltaTime );
        }

        if ( !IsDisplayTextureValid() ) {
            SuspendInput();
            ImGui::End();
            return;
        }

        UpdateAnimationDrop();
        ApplyPickingResult();
        DrawSceneAnnotations();
        DrawAudioListenerNames();

        if ( mEditorState->mViewSettings.mShowGizmos &&
             ( !mEditorState->mRuntimeActive || mEditorState->mViewSettings.mShowGizmosInPlayMode ) ) {
            if ( !mEditorState->mIsImmersive && !mEditorState->mIsFlatWorkspace ) {
                DrawOrientationAxis();
            }

            if ( mCursorTool == CursorTool::eSelect ) {
                UpdateManipulation();
                DrawManipulationGizmos();
            }
        }

        UpdateSceneContextMenu();
        UpdateCameraWheel();
        OnEntityRightClickMenu();
        BlankSpacePopupMenu();

        // Placing a decal or dragging a handle takes the click before selection does. The hand holds no handles.
        const bool isPlacing{ UpdateDecalPlacement() || UpdateFocusPick() };
        const bool holdsHandle{ !isPlacing && mCursorTool != CursorTool::ePan && ( UpdateBoxHandles() || UpdatePath() || UpdateWaterArrows() ) };

        if ( !isPlacing && !holdsHandle ) {
            UpdateCursorTool();
        }

        if ( mCursorTool != CursorTool::eGrabSoftBody ) {
            DrawSoftBodyVertices( entt::null, 0 );
        }

        UpdateTextureDrop();
        UpdateMaterialDrop();

        // Utility/orientation overlays may have blocked input after the image
        // was drawn. Publish their final state for the next platform event.
        mPanelIsHovered = mSceneImageHovered && !mPickingBlockedByOverlay;

        ImGui::End();
    }

    auto ViewportPanel::BlankSpacePopupMenu() -> void {
        MKT_BEGIN_PROFILER();

        ImGui::SetNextWindowPos( mContextPopupPosition, ImGuiCond_Appearing );
        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 11.0f, 11.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 12.0f, 12.0f } };

        if ( ImGui::BeginPopup( "##ViewportPanelBackgroundMenu" ) ) {
            if ( !mEditorState->mActiveScene || mContextScene != mEditorState->mActiveScene ) {
                ImGui::CloseCurrentPopup();
            }
            else if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_create_empty_object", "Create empty object" ).c_str() ) ) {
                ( void )PushActor( *mEditorState, scene::ActorCreateInfo{
                    .mName = MKT_LOC( "viewport_empty_object" ).c_str(),
                    .mEntityType = scene::ActorType::eEmpty } );
            }
            else if ( ImGui::BeginMenu( imgui::widget::LocalizedLabel( "viewport_3d_object", "3D Object" ).c_str() ) ) {
                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_cube", "Cube" ).c_str() ) ) {
                    AddEntityWithModel( mEditorState->GetPrefabReference( PrefabModelType::eCube ), nullptr );
                }

                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_cone", "Cone" ).c_str() ) ) {
                    AddEntityWithModel( mEditorState->GetPrefabReference( PrefabModelType::eCone ), nullptr );
                }

                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_cylinder", "Cylinder" ).c_str() ) ) {
                    AddEntityWithModel( mEditorState->GetPrefabReference( PrefabModelType::eCylinder ), nullptr );
                }

                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_sphere", "Sphere" ).c_str() ) ) {
                    AddEntityWithModel( mEditorState->GetPrefabReference( PrefabModelType::eSphere ), nullptr );
                }

                ImGui::EndMenu();
            }

            ImGui::EndPopup();
        }
    }

    auto ViewportPanel::AddEntityWithModel( const asset::AssetRef<asset::Model> &model, scene::Actor *root ) -> void {
        MKT_BEGIN_PROFILER();

        ( void )PushActor( *mEditorState, {
            .mRoot = root,
            .mName = eastl::string{ model.GetPath().GetStem() },
            .mModelAsset = model,
            .mEntityType = scene::ActorType::eMesh,
        } );
    }

    auto ViewportPanel::OnEntityRightClickMenu() -> void {
        MKT_BEGIN_PROFILER();

        ImGui::SetNextWindowPos( mContextPopupPosition, ImGuiCond_Appearing );

        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 11.0f, 11.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 12.0f, 12.0f } };

        if ( ImGui::BeginPopup( "##ViewportPanelEntityMenu" ) ) {
            auto *entity{ mEditorState->mActiveScene && mContextScene == mEditorState->mActiveScene
                              ? mEditorState->mActiveScene->FindByID( mContextEntityID )
                              : nullptr };

            if ( !entity ) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }

            if ( ImGui::BeginMenu( imgui::widget::LocalizedLabel( "viewport_add_component", "Add component" ).c_str() ) ) {
                DrawAddComponentMenu( *mEditorState, entity );
                ImGui::EndMenu();
            }

            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_remove_object", "Remove object" ).c_str() ) ) {
                const core::u64 id{ entity->GetComponent<scene::TagComponent>().GetGuid() };
                DeleteActors( *mEditorState, eastl::span<const core::u64>{ &id, 1 } );
            }

            else if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "viewport_create_empty_child", "Create empty child" ).c_str() ) ) {
                scene::ActorCreateInfo createInfo{
                    .mRoot = entity,
                    .mName = MKT_LOC( "viewport_empty_object" ).c_str(),
                    .mEntityType = scene::ActorType::eEmpty,
                };

                ( void )PushActor( *mEditorState, eastl::move( createInfo ) );
            }

            // DrawPrefabMenu( entity );
            // DrawCanvasMenu( entity );
            // DrawInterfaceElements( entity );
            // DrawModelLoadMenu( entity );
            // DrawLightMenuItems( entity );
            // DrawTextMenu( entity );

            ImGui::EndPopup();
        }
    }

    ViewportPanel::~ViewportPanel() {
        ReleaseSoftBodyGrab();
    }

    auto ViewportPanel::SuspendInput() -> void {
        ReleaseTerrainStroke();
        ReleaseSoftBodyGrab();

        mPanDepth.reset();
        mPanelIsHovered = false;
        mPanelIsFocused = false;
        mSceneImageHovered = false;
        mRightMouseGesture = RightMouseGesture::eIdle;
    }

    auto ViewportPanel::IsCameraNavigating() const -> bool {
        return mRightMouseGesture == RightMouseGesture::eNavigate;
    }

    auto ViewportPanel::SetGizmoType( imgui::GizmoType type ) -> void {
        if ( type == imgui::GizmoType::eUniversal && !mEditorState->mViewSettings.mAllowUniversalGizmo ) {
            return;
        }

        SetCursorTool( CursorTool::eSelect );
        mGizmoType = type;
    }

    auto ViewportPanel::SetGizmoMode( imgui::GizmoMode mode ) -> void {
        mGizmoMode = mode;
    }

    auto ViewportPanel::SetTexture( renderer::rhi::TextureHandle texture ) -> void {
        mColorImage = texture;
    }

    auto ViewportPanel::SetEnableUtilityOverlay( bool enable ) -> void {
        mEnableUtilityOverlay = enable;
    }

    auto ViewportPanel::SetEnablePerformanceOverlay( bool enable ) -> void {
        mEditorState->mShowRendererInfo = enable;
    }

    auto ViewportPanel::GetWidth() const -> float {
        return mViewportWidth;
    }

    auto ViewportPanel::GetHeight() const -> float {
        return mViewportHeight;
    }

    auto ViewportPanel::DrawPerformanceOverlay( bool showOnlyFps ) -> void {
        MKT_BEGIN_PROFILER();

        ImGuiWindowFlags overlayFlags{
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove
        };

        ImVec2 windowPos{};
        ImVec2 windowPosPivot{};
        windowPos.x = mViewport.mX + mViewport.mWidth - 12.0f;
        windowPos.y = mViewport.mY + mViewport.mHeight - 12.0f;
        windowPosPivot.x = 1.0f;
        windowPosPivot.y = 1.0f;

        ImGui::SetNextWindowBgAlpha( 0.35f );

        // Pivot defines which part of the window (main viewport) aligns with 'windowPos'.
        // ImVec2(X, Y) ranges from 0.0f (left/top) to 1.0f (right/bottom):
        //   - ImVec2(0.0f, 0.0f) : Top-left corner (Default behavior)
        //   - ImVec2(0.5f, 0.5f) : Exact center of the window (Great for centered popups)
        //   - ImVec2(1.0f, 1.0f) : Bottom-right corner (Great for bottom-right corner overlays)
        ImGui::SetNextWindowPos( windowPos, ImGuiCond_Always, windowPosPivot );
        ImGui::SetNextWindowSize( ImVec2{ 0.f, 0.f }, ImGuiCond_Always );

        ImGui::SetNextWindowViewport( mPanelViewport->ID );

        imgui::ImGuiScopedStyleVar innerPadding( ImGuiStyleVar_WindowPadding, ImVec2( 10.0f, 10.0f ) );
        imgui::ImGuiScopedStyleVar windowRounding( ImGuiStyleVar_WindowRounding, 2.0f );
        imgui::ImGuiScopedStyleVar windowBorderSize( ImGuiStyleVar_WindowBorderSize, 0.0f );

        const eastl::string nodeID{ string::Format( "##ViewportPanelPerformanceOverlay" ) };

        if ( imgui::BeginWindow( nodeID.c_str(), nullptr, overlayFlags ) ) {
            ImGui::Text( "%.1f FPS (%.1f ms)", ImGui::GetIO().Framerate, 1000.0f / ImGui::GetIO().Framerate );

            if ( !showOnlyFps && mEditorState->mEditorRenderer ) {
                const auto statistics{ GetDiagnostics( *mEditorState->mEditorRenderer ).GetStatistics() };
                const auto &commands{ statistics.mCommands };
                ImGui::Text( "GPU: %.*s", core::as<int>( statistics.mGraphicsDeviceName.size() ), statistics.mGraphicsDeviceName.data() );

                if ( const auto *system{ core::SystemStats::GetPtr() } ) {
                    const auto cpu{ system->GetCpuName() };
                    ImGui::Text( "CPU: %.*s", core::as<int>( cpu.size() ), cpu.data() );
                }

                if ( const auto *time{ core::TimeService::GetPtr() } ) {
                    ImGui::Text( "Budget: %.2f ms", time->GetFrameBudget() );
                }

                ImGui::Text( "Draw calls: %llu", commands.mDrawCallCount );
                ImGui::Text( "Dispatches: %llu", commands.mDispatchCallCount );
                ImGui::Text( "Pipeline binds: %llu", commands.mPipelineBindCount );
                ImGui::Text( "Image barriers: %llu", commands.mBarriers.mImageCount );
                ImGui::Text( "Buffer barriers: %llu", commands.mBarriers.mBufferCount );
                ImGui::Text( "Memory barriers: %llu", commands.mBarriers.mMemoryCount );
                ImGui::Text( "Barrier submissions (batches): %llu", commands.mBarriers.mCallCount );
                ImGui::Text( "Graphics queue workload switches: %u", statistics.mWorkloadSwitchCount );
            }
        }

        ImGui::End();
    }

    auto ViewportPanel::IsDisplayTextureValid() const -> bool {
        return !mColorImage.IsEmpty();
    }

    auto ViewportPanel::DrawFinalImage() -> void {
        MKT_BEGIN_PROFILER();

        mSceneImageHovered = false;
        const ImVec2 available{ ImGui::GetContentRegionAvail() };
        ImVec2 dim{ available };

        if ( mAspectRatio > 0.0f && available.x > 0.0f && available.y > 0.0f ) {
            dim.y = glm::min( available.y, available.x / mAspectRatio );
            dim.x = dim.y * mAspectRatio;
            const ImVec2 position{ ImGui::GetCursorScreenPos() };
            ImGui::GetWindowDrawList()->AddRectFilled( position,
                { position.x + available.x, position.y + available.y }, imgui::GetColorU32( imgui::ThemeColor::eViewportBackground ) );
        }

        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 imageOrigin{ origin.x + ( available.x - dim.x ) * 0.5f, origin.y + ( available.y - dim.y ) * 0.5f };

        ImGui::SetCursorScreenPos( imageOrigin );

        mViewport = ViewportInfo{ .mX = imageOrigin.x, .mY = imageOrigin.y, .mWidth = dim.x, .mHeight = dim.y };
        const bool hasImageArea{ dim.x > 0.0f && dim.y > 0.0f };

        if ( hasImageArea ) {
            // Request the first frame even if its output texture is not ready yet.
            mEditorState->mScenePreviewRequested = true;
            mViewportWidth = dim.x;
            mViewportHeight = dim.y;

            // Before the first panel layout these dimensions are only defaults.
            // Use the actual image area for both gizmos and the scene rendered
            // later this frame. Hidden or collapsed panels retain the last size.
            if ( mEditorState->mActiveCamera ) {
                mEditorState->mActiveCamera->SetViewportSize( dim.x, dim.y );
            }
        }

        if ( hasImageArea && !IsDisplayTextureValid() ) {
            const auto message{ MKT_LOC( "viewport_preparing_scene" ) };
            const ImVec2 textSize{ ImGui::CalcTextSize( message.c_str() ) };
            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddRectFilled( imageOrigin, { imageOrigin.x + dim.x, imageOrigin.y + dim.y }, imgui::GetColorU32( imgui::ThemeColor::eViewportEmpty ) );
            draw->AddText( { imageOrigin.x + glm::max( 0.0f, ( dim.x - textSize.x ) * .5f ), imageOrigin.y + glm::max( 0.0f, ( dim.y - textSize.y ) * .5f ) }, ImGui::GetColorU32( ImGuiCol_Text ), message.c_str() );

            // Retain the measured image rectangle and render request, but no
            // hit target or scene interaction until a matching frame arrives.
            ImGui::Dummy( dim );
            return;
        }

        // No flipping, the final image is already in the correct viewport coordinates
        // In the case of vulkan this is also taken into account when setting up the viewport
        if ( hasImageArea && IsDisplayTextureValid() ) {
            // ImGui bindings are tracked per frame, even when scene rendering
            // pauses for a save/load operation. Retain the texture, not its ID.
            const ImTextureID imageID{ imgui::ImGuiService::Get()->GetTextureID( mColorImage ) };

            if ( imageID == 0 ) {
                ImGui::Dummy( dim );
                return;
            }

            ImGui::Image( imageID, ImVec2{ dim.x, dim.y } );
            // The brush owns an invisible item over this image while dragging.
            // Its active ID must not hide the image's hover state on later frames.

            mSceneImageHovered = ImGui::IsItemHovered( mCursorTool == CursorTool::eLandscape || mCursorTool == CursorTool::eTiles ? ImGuiHoveredFlags_AllowWhenBlockedByActiveItem : ImGuiHoveredFlags_None );
            
            const auto min{ ImGui::GetItemRectMin() };
            const auto max{ ImGui::GetItemRectMax() };

            mViewport = ViewportInfo{ 
                .mX = min.x, 
                .mY = min.y, 
                .mWidth = max.x - min.x, 
                .mHeight = max.y - min.y 
            };

            DrawCameraFrustum();
            DrawDecalBoxes();
            DrawReflectionProbeVolumes();
            DrawBoxHandles();
            DrawPath();
            DrawWaterArrows();
            DrawPilotBar();
            DrawPrefabBar();
        }
    }

    auto ViewportPanel::DrawPrefabBar() -> void {
        auto &prefab{ mEditorState->mOpenPrefab };

        if ( !prefab.IsOpen() ) {
            return;
        }

        const auto &style{ ImGui::GetStyle() };
        const auto back{ GetLeavePrefabLabel( *mEditorState ) };
        const auto save{ MKT_LOC( "prefab_stage_save" ) };
        const core::f32 gap{ style.ItemSpacing.x * 2.0f };
        const core::f32 height{ ImGui::GetFrameHeight() };
        const core::f32 backWidth{ imgui::widget::IconLabelButtonWidth( ICON_MD_ARROW_BACK, back ) };
        const core::f32 nameWidth{ ImGui::CalcTextSize( ICON_MDI_PACKAGE_VARIANT_CLOSED ).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize( prefab.mName.c_str() ).x };
        const core::f32 saveWidth{ ImGui::CalcTextSize( save.c_str() ).x + 2.0f * style.FramePadding.x };
        const core::f32 width{ backWidth + nameWidth + saveWidth + 2.0f * gap + 2.0f * style.WindowPadding.x };

        // One above the other when a camera is looked through as well.
        const core::f32 bar{ height + 2.0f * style.WindowPadding.y };
        const core::f32 lift{ mEditorState->mCameraPilot.GetCamera() != 0 ? bar + style.ItemSpacing.y : 0.0f };
        ImGui::SetCursorScreenPos( { mViewport.mX + ( mViewport.mWidth - width ) * 0.5f, mViewport.mY + mViewport.mHeight - height - 4.0f * style.WindowPadding.y - lift } );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_PopupBg ) );

        if ( ImGui::BeginChild( "##PrefabBar", { width, bar }, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            if ( imgui::widget::IconLabelButton( "##LeavePrefab", ICON_MD_ARROW_BACK, back, false, { backWidth, height } ) ) {
                prefab.mWantsBack = true;
            }

            ImGui::SameLine( 0.0f, gap );
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::ePrefab ), "%s", ICON_MDI_PACKAGE_VARIANT_CLOSED );
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            ImGui::TextUnformatted( prefab.mName.c_str() );
            ImGui::SameLine( 0.0f, gap );
            ImGui::BeginDisabled( !mEditorState->mUndo.IsUnsaved( { .mKind = UndoDocumentKind::eScene } ) );

            if ( ImGui::Button( save.c_str(), { saveWidth, height } ) ) {
                prefab.mWantsSave = true;
            }

            ImGui::EndDisabled();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    auto ViewportPanel::DrawPilotBar() -> void {
        const auto &world{ mEditorState->mActiveScene };
        const auto *camera{ world && mEditorState->mCameraPilot.GetCamera() != 0 ? world->FindByID( mEditorState->mCameraPilot.GetCamera() ) : nullptr };

        if ( !camera ) {
            return;
        }

        const ImVec2 minimum{ mViewport.mX, mViewport.mY };
        const ImVec2 maximum{ mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight };
        DrawPictureGuides( *ImGui::GetWindowDrawList(), minimum, maximum, mEditorState->mViewSettings.mGuides );

        const auto &style{ ImGui::GetStyle() };
        const auto &name{ camera->GetComponent<scene::TagComponent>().GetTag() };
        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const auto buttons{ mEditorState->mTakesSequenceKeys ? 3.0f : 2.0f };
        const auto text{ ImGui::CalcTextSize( ICON_MDI_VIDEO ).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize( name.c_str() ).x };
        const auto width{ text + buttons * ( size.x + style.ItemSpacing.x ) + 2.0f * style.WindowPadding.x };
        ImGui::SetCursorScreenPos( { ( minimum.x + maximum.x - width ) * 0.5f, maximum.y - size.y - 4.0f * style.WindowPadding.y } );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_PopupBg ) );

        if ( ImGui::BeginChild( "##PilotBar", { width, size.y + 2.0f * style.WindowPadding.y }, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( ICON_MDI_VIDEO );
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            ImGui::TextUnformatted( name.c_str() );
            ImGui::SameLine();
            DrawPictureGuidesButton( mEditorState->mViewSettings.mGuides );

            if ( mEditorState->mTakesSequenceKeys ) {
                ImGui::SameLine();

                if ( imgui::widget::IconButton( "##PilotKey", ICON_MDI_RHOMBUS, size ) ) {
                    mEditorState->mSequenceKey.Request( { .mActor = mEditorState->mCameraPilot.GetCamera() } );
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "pilot_key" ).c_str() );
            }

            ImGui::SameLine();

            if ( imgui::widget::IconButton( "##PilotStop", ICON_MDI_CLOSE, size ) ) {
                mEditorState->mCameraPilot.Stop( *mEditorState );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "pilot_stop" ).c_str() );
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    auto ViewportPanel::DrawCameraFrustum() -> void {
        if ( !mEditorState->mGameCamera || !mEditorState->mActiveCamera ||
             !mEditorState->mEditorRenderer->GetSettings().mVisualizeFrustum ) {
            return;
        }
        // Project the main camera's eight clip-volume corners into the Scene camera.
        // Clip each edge before dividing by W, including when the observer is inside it.
        const auto transform{ mEditorState->mActiveCamera->GetViewProjection() *
                              glm::inverse( mEditorState->mGameCamera->GetViewProjection() ) };
        core::float4 corners[8]{};

        for ( core::u32 index{}; index < 8; ++index ) {
            corners[index] = transform * core::float4{ ( index & 1 ) ? 1.0f : -1.0f,
                ( index & 2 ) ? 1.0f : -1.0f, ( index & 4 ) ? 1.0f : 0.0f, 1.0f };
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY },
            { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        for ( const auto &edge: kBoxEdges ) {
            DrawClipSpaceLine( *draw, corners[edge[0]], corners[edge[1]], imgui::GetColorU32( imgui::ThemeColor::eFrustum ), kOverlayLineWidth );
        }

        draw->PopClipRect();
    }

    // A segment given in clip space, clipped to the view volume before the divide by W, so it draws
    // correctly even when it passes behind the camera.
    auto ViewportPanel::DrawClipSpaceLine( ImDrawList &draw, core::float4 a, core::float4 b, ImU32 color, core::f32 width ) const -> void {
        constexpr core::float4 planes[6]{ { 1, 0, 0, 1 }, { -1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, -1, 0, 1 }, { 0, 0, 1, 0 }, { 0, 0, -1, 1 } };
        constexpr core::f32 minW{ 1e-7f };

        for ( const auto &plane: planes ) {
            const float da{ glm::dot( a, plane ) };
            const float db{ glm::dot( b, plane ) };

            if ( da < 0.0f && db < 0.0f ) {
                return;
            }

            if ( ( da < 0.0f ) != ( db < 0.0f ) ) {
                const core::float4 intersection{ glm::mix( a, b, da / ( da - db ) ) };

                if ( da < 0.0f ) {
                    a = intersection;
                }
                else {
                    b = intersection;
                }
            }
        }

        if ( a.w <= minW || b.w <= minW ) {
            return;
        }

        const auto screen = [this]( const core::float4 &clip ) -> ImVec2 {
            return { mViewport.mX + ( clip.x / clip.w * 0.5f + 0.5f ) * mViewport.mWidth, mViewport.mY + ( 0.5f - clip.y / clip.w * 0.5f ) * mViewport.mHeight };
        };

        draw.AddLine( screen( a ), screen( b ), color, width );
    }

    // Face f of a box: axis f / 2 ( X, Y, Z ), on its positive side when f is odd.
    static auto GetFaceAxis( core::i32 face ) -> core::i32 {
        return face / 2;
    }

    static auto GetFaceSign( core::i32 face ) -> core::f32 {
        return ( face & 1 ) != 0 ? 1.0f : -1.0f;
    }

    // Where the mouse ray passes closest to the line centre + axis * t: that t. False when they are
    // nearly parallel. With w = centre - origin, b = axis . ray, d = axis . w, e = ray . w ( both
    // unit ): t = ( b e - d ) / ( 1 - b^2 ).
    static auto GetClosestAxisParameter( const core::float3 &centre, const core::float3 &axis, const core::float3 &origin, const core::float3 &ray,
        core::f32 &t ) -> bool {
        const auto w{ centre - origin };
        const auto b{ glm::dot( axis, ray ) };
        const auto denominator{ 1.0f - b * b };

        if ( denominator < kParallelEpsilon ) {
            return false;
        }

        t = ( b * glm::dot( ray, w ) - glm::dot( axis, w ) ) / denominator;
        return true;
    }

    // The selected probes' influence and proxy volumes, and their capture points; and the boxes of baked light and fog.
    // Where an actor is, along the axes of the world.
    static auto GetUprightFrame( const scene::Actor &actor ) -> core::float4x4 {
        core::float4x4 frame{ 1.0f };
        frame[3] = actor.GetComponent<scene::TransformComponent>().GetWorldTransform()[3];
        return frame;
    }

    auto ViewportPanel::DrawReflectionProbeVolumes() -> void {
        auto *scene{ mEditorState->mActiveScene };
        const auto *camera{ mEditorState->mActiveCamera };

        if ( !scene || !camera || mEditorState->mRuntimeActive ) {
            return;
        }

        const auto viewProjection{ camera->GetViewProjection() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        // A box of full @p size in the actor's frame, or a sphere of @p radius as three great circles.
        const auto drawVolume = [&]( const core::float4x4 &world, bool sphere, const core::float3 &size, core::f32 radius, ImU32 color ) {
            if ( !sphere ) {
                const auto box{ viewProjection * world * glm::scale( core::float4x4{ 1.0f }, size ) };
                const auto corner = [&]( core::u32 index ) {
                    return box * core::float4{ ( index & 1 ) ? 0.5f : -0.5f, ( index & 4 ) ? 0.5f : -0.5f, ( index & 2 ) ? 0.5f : -0.5f, 1.0f };
                };

                for ( const auto &edge: kBoxEdges ) {
                    DrawClipSpaceLine( *draw, corner( edge[0] ), corner( edge[1] ), color, kOverlayLineWidth );
                }

                return;
            }

            // The actor's rotation and position, with the radius scaled by its largest axis, as shading does.
            const core::float3 scales{ glm::length( core::float3{ world[0] } ), glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) };
            const auto scaled{ radius * glm::max( scales.x, glm::max( scales.y, scales.z ) ) };
            core::float4x4 frame{ world };

            for ( core::u32 axis{}; axis < 3; ++axis ) {
                frame[axis] = scales[axis] > 0.0f ? core::float4{ core::float3{ world[axis] } / scales[axis] * scaled, 0.0f } : core::float4{};
            }

            const auto ball{ viewProjection * frame };

            for ( core::u32 plane{}; plane < 3; ++plane ) {
                for ( core::u32 segment{}; segment < kSphereSegments; ++segment ) {
                    const auto point = [&]( core::u32 index ) {
                        const auto angle{ glm::two_pi<core::f32>() * static_cast<core::f32>( index ) / static_cast<core::f32>( kSphereSegments ) };
                        core::float4 local{ 0.0f, 0.0f, 0.0f, 1.0f };
                        local[( plane + 1 ) % 3] = glm::cos( angle );
                        local[( plane + 2 ) % 3] = glm::sin( angle );
                        return ball * local;
                    };

                    DrawClipSpaceLine( *draw, point( segment ), point( segment + 1 ), color, kOverlayLineWidth );
                }
            }
        };

        for ( const auto id: mEditorState->mSelectedEntityIDs ) {
            const auto *actor{ scene->FindByID( id ) };

            if ( actor && actor->HasComponent<scene::ProbeVolumeComponent>() ) {
                drawVolume( actor->GetComponent<scene::TransformComponent>().GetWorldTransform(), false,
                    actor->GetComponent<scene::ProbeVolumeComponent>().mSize, 0.0f, imgui::GetColorU32( imgui::ThemeColor::eProbe ) );
            }

            if ( actor && actor->HasComponent<scene::NavigationSurfaceComponent>() && actor->GetComponent<scene::NavigationSurfaceComponent>().mArea == scene::NavigationArea::eBox ) {
                drawVolume( GetUprightFrame( *actor ), false, actor->GetComponent<scene::NavigationSurfaceComponent>().mSize, 0.0f, imgui::GetColorU32( imgui::ThemeColor::eVolume ) );
            }

            if ( actor && actor->HasComponent<scene::FogComponent>() && actor->GetComponent<scene::FogComponent>().GetShape() != scene::FogShape::eGlobal ) {
                drawVolume( actor->GetComponent<scene::TransformComponent>().GetWorldTransform(), false,
                    actor->GetComponent<scene::FogComponent>().GetDimensions(), 0.0f, imgui::GetColorU32( imgui::ThemeColor::eVolume ) );
            }

            if ( actor && actor->HasComponent<scene::WeatherComponent>() && !actor->GetComponent<scene::WeatherComponent>().mIsEverywhere ) {
                drawVolume( actor->GetComponent<scene::TransformComponent>().GetWorldTransform(), false,
                    actor->GetComponent<scene::WeatherComponent>().mSize, 0.0f, imgui::GetColorU32( imgui::ThemeColor::eVolume ) );
            }

            // A clip's box comes from its file.
            if ( actor && actor->HasComponent<scene::SmokeComponent>() ) {
                const auto *smokes{ scene->GetRenderState()->FindExtension<renderer::SmokeWorld>() };
                const auto *volume{ smokes ? smokes->Find( id ) : nullptr };
                const auto size{ volume && volume->GetBytes() != 0 ? core::float3{ volume->GetBricks() * asset::kSmokeBrickSide } * volume->GetVoxelSize()
                                                                  : actor->GetComponent<scene::SmokeComponent>().mSize };
                drawVolume( actor->GetComponent<scene::TransformComponent>().GetWorldTransform(), false, size, 0.0f, imgui::GetColorU32( imgui::ThemeColor::eVolume ) );
            }

            if ( !actor || !actor->HasComponent<scene::ReflectionProbeComponent>() ) {
                continue;
            }

            const auto &probe{ actor->GetComponent<scene::ReflectionProbeComponent>() };
            const auto &world{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
            const bool sphere{ probe.mShape == scene::ReflectionProbeShape::eSphere };
            drawVolume( world, sphere, probe.mInfluenceSize, probe.mInfluenceRadius, imgui::GetColorU32( imgui::ThemeColor::eProbe ) );
            drawVolume( world, sphere, probe.mProxySize, probe.mProxyRadius, imgui::GetColorU32( imgui::ThemeColor::eProbeProxy ) );

            // The capture point: a small cross.
            const auto capture{ core::float3{ world * core::float4{ probe.mCaptureOffset, 1.0f } } };

            for ( core::u32 axis{}; axis < 3; ++axis ) {
                core::float3 offset{};
                offset[axis] = kCaptureMarkerSize;
                DrawClipSpaceLine( *draw, viewProjection * core::float4{ capture - offset, 1.0f }, viewProjection * core::float4{ capture + offset, 1.0f },
                    imgui::GetColorU32( imgui::ThemeColor::eProbe ), kOverlayLineWidth );
            }
        }

        draw->PopClipRect();
    }

    // The selected decals' boxes and projection arrows ( from the box's top, +Y, down to its bottom ).
    auto ViewportPanel::DrawDecalBoxes() -> void {
        auto *scene{ mEditorState->mActiveScene };
        const auto *camera{ mEditorState->mActiveCamera };

        if ( !scene || !camera || mEditorState->mRuntimeActive ) {
            return;
        }

        const auto viewProjection{ camera->GetViewProjection() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        for ( const auto id: mEditorState->mSelectedEntityIDs ) {
            const auto *actor{ scene->FindByID( id ) };

            if ( !actor || !actor->HasComponent<scene::DecalComponent>() ) {
                continue;
            }

            const auto &decal{ actor->GetComponent<scene::DecalComponent>() };
            const auto box{ viewProjection * actor->GetComponent<scene::TransformComponent>().GetWorldTransform() *
                            glm::scale( core::float4x4{ 1.0f }, glm::max( decal.mSize, core::float3{ kMinBoxSize } ) ) };
            const auto corner = [&]( core::u32 index ) {
                return box * core::float4{ ( index & 1 ) ? 0.5f : -0.5f, ( index & 4 ) ? 0.5f : -0.5f, ( index & 2 ) ? 0.5f : -0.5f, 1.0f };
            };

            for ( const auto &edge: kBoxEdges ) {
                DrawClipSpaceLine( *draw, corner( edge[0] ), corner( edge[1] ), imgui::GetColorU32( imgui::ThemeColor::eVolume ), kOverlayLineWidth );
            }

            // The arrow: down the projection, with a head of two strokes at the bottom.
            const auto top{ box * core::float4{ 0.0f, 0.5f, 0.0f, 1.0f } };
            const auto bottom{ box * core::float4{ 0.0f, -0.5f, 0.0f, 1.0f } };
            DrawClipSpaceLine( *draw, top, bottom, imgui::GetColorU32( imgui::ThemeColor::eVolume ), kOverlayLineWidth );
            DrawClipSpaceLine( *draw, box * core::float4{ -kArrowHead, -0.5f + kArrowHead, 0.0f, 1.0f }, bottom, imgui::GetColorU32( imgui::ThemeColor::eVolume ), kOverlayLineWidth );
            DrawClipSpaceLine( *draw, box * core::float4{ kArrowHead, -0.5f + kArrowHead, 0.0f, 1.0f }, bottom, imgui::GetColorU32( imgui::ThemeColor::eVolume ), kOverlayLineWidth );
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::FindBoxHandles() const -> eastl::optional<BoxHandles> {
        const auto &state{ *mEditorState };

        if ( !state.mActiveScene || !state.mActiveCamera || state.mRuntimeActive || state.mSelectedEntityIDs.size() != 1 ) {
            return eastl::nullopt;
        }

        auto *actor{ state.mActiveScene->FindByID( *state.mSelectedEntityIDs.begin() ) };

        if ( !actor ) {
            return eastl::nullopt;
        }

        const auto &world{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform() };

        if ( actor->HasComponent<scene::DecalComponent>() ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eDecal,
                .mWorld = world,
                .mSize = glm::max( actor->GetComponent<scene::DecalComponent>().mSize, core::float3{ kMinBoxSize } ),
            };
        }

        if ( actor->HasComponent<scene::FogComponent>() && actor->GetComponent<scene::FogComponent>().GetShape() != scene::FogShape::eGlobal ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eFog,
                .mWorld = world,
                .mSize = actor->GetComponent<scene::FogComponent>().GetDimensions(),
            };
        }

        if ( actor->HasComponent<scene::SmokeComponent>() && actor->GetComponent<scene::SmokeComponent>().mMode == scene::SmokeMode::eSimulated ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eSmoke,
                .mWorld = world,
                .mSize = actor->GetComponent<scene::SmokeComponent>().mSize,
            };
        }

        if ( actor->HasComponent<scene::WeatherComponent>() && !actor->GetComponent<scene::WeatherComponent>().mIsEverywhere ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eWeather,
                .mWorld = world,
                .mSize = actor->GetComponent<scene::WeatherComponent>().mSize,
            };
        }

        if ( actor->HasComponent<scene::ProbeVolumeComponent>() ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eProbeVolume,
                .mWorld = world,
                .mSize = actor->GetComponent<scene::ProbeVolumeComponent>().mSize,
            };
        }

        if ( actor->HasComponent<scene::NavigationSurfaceComponent>() && actor->GetComponent<scene::NavigationSurfaceComponent>().mArea == scene::NavigationArea::eBox ) {
            return BoxHandles{
                .mActor = actor,
                .mVolume = HandleVolume::eNavigation,
                .mWorld = GetUprightFrame( *actor ),
                .mSize = actor->GetComponent<scene::NavigationSurfaceComponent>().mSize,
            };
        }

        if ( !actor->HasComponent<scene::ReflectionProbeComponent>() ) {
            return eastl::nullopt;
        }

        // A drag keeps the volume it began with.
        const auto &probe{ actor->GetComponent<scene::ReflectionProbeComponent>() };
        const bool proxy{ mBoxHandleDrag.mFace >= 0 ? mBoxHandleDrag.mStart.mVolume == HandleVolume::eProbeProxy :
                                                      !ImGui::GetIO().WantTextInput && ImGui::IsKeyDown( kProxyHandlesKey ) };
        BoxHandles handles{
            .mActor = actor,
            .mVolume = proxy ? HandleVolume::eProbeProxy : HandleVolume::eProbeInfluence,
            .mWorld = world,
            .mSize = proxy ? probe.mProxySize : probe.mInfluenceSize,
            .mSphere = probe.mShape == scene::ReflectionProbeShape::eSphere,
        };

        // A sphere's radius scales with the actor's largest axis, as in shading.
        if ( handles.mSphere ) {
            const core::float3 scales{ glm::length( core::float3{ world[0] } ), glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) };
            const auto largest{ glm::max( scales.x, glm::max( scales.y, scales.z ) ) };

            for ( core::i32 axis{}; axis < 3; ++axis ) {
                handles.mWorld[axis] *= scales[axis] > 0.0f ? largest / scales[axis] : 0.0f;
            }

            handles.mSize = core::float3{ 2.0f * ( proxy ? probe.mProxyRadius : probe.mInfluenceRadius ) };
        }

        return handles;
    }

    auto ViewportPanel::GetHandlePosition( const BoxHandles &handles, core::i32 face ) const -> eastl::optional<ImVec2> {
        const auto axis{ GetFaceAxis( face ) };
        core::float4 local{ 0.0f, 0.0f, 0.0f, 1.0f };
        local[axis] = 0.5f * GetFaceSign( face ) * handles.mSize[axis];

        return GetScreenPosition( core::float3{ handles.mWorld * local } );
    }

    auto ViewportPanel::GetScreenPosition( const core::float3 &world ) const -> eastl::optional<ImVec2> {
        const auto clip{ mEditorState->mActiveCamera->GetViewProjection() * core::float4{ world, 1.0f } };

        if ( clip.w <= 0.0f ) {
            return eastl::nullopt;
        }

        return ImVec2{ mViewport.mX + ( clip.x / clip.w * 0.5f + 0.5f ) * mViewport.mWidth,
            mViewport.mY + ( 0.5f - clip.y / clip.w * 0.5f ) * mViewport.mHeight };
    }

    auto ViewportPanel::DrawBoxHandles() -> void {
        const auto handles{ FindBoxHandles() };

        if ( !handles ) {
            return;
        }

        const auto color{ handles->mVolume == HandleVolume::eDecal || handles->mVolume == HandleVolume::eFog ? imgui::GetColorU32( imgui::ThemeColor::eVolume ) :
                          handles->mVolume == HandleVolume::eProbeProxy ? imgui::GetColorU32( imgui::ThemeColor::eProbeProxy ) : imgui::GetColorU32( imgui::ThemeColor::eProbe ) };
        const auto active{ mBoxHandleDrag.mFace >= 0 ? mBoxHandleDrag.mFace : mBoxHandleHovered };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        for ( core::i32 face{}; face < static_cast<core::i32>( kBoxFaceCount ); ++face ) {
            if ( const auto centre{ GetHandlePosition( *handles, face ) } ) {
                draw->AddRectFilled( { centre->x - kBoxHandleHalfSize, centre->y - kBoxHandleHalfSize },
                    { centre->x + kBoxHandleHalfSize, centre->y + kBoxHandleHalfSize }, face == active ? imgui::GetColorU32( imgui::ThemeColor::eGizmoActive ) : color );
            }
        }

        draw->PopClipRect();
    }

    // Dragging a handle moves that face along its axis to where the mouse ray passes closest to it;
    // the opposite face stays, so the volume's size and centre change together. Shift moves both
    // faces, keeping the centre; a sphere always keeps its own. Undo records the whole actor.
    auto ViewportPanel::UpdateBoxHandles() -> bool {
        const auto handles{ FindBoxHandles() };
        auto &drag{ mBoxHandleDrag };
        mBoxHandleHovered = -1;

        if ( !handles || ImGuizmo::IsUsing() || mCursorTool == CursorTool::eLandscape || mCursorTool == CursorTool::eTiles || ( drag.mFace >= 0 && drag.mActor != handles->mActor->GetComponent<scene::TagComponent>().GetGuid() ) ) {
            drag = {};
            return false;
        }

        auto &actor{ *handles->mActor };
        core::float3 origin{};
        core::float3 direction{};

        if ( !GetCursorRay( origin, direction ) ) {
            return drag.mFace >= 0;
        }

        const auto ray{ glm::normalize( direction ) };

        if ( drag.mFace < 0 ) {
            const bool available{ mSceneImageHovered && ImGui::IsWindowHovered() && !mPickingBlockedByOverlay && !ImGuizmo::IsOver() &&
                                  !ImGui::GetIO().KeyAlt && !ImGui::GetDragDropPayload() };

            if ( !available ) {
                return false;
            }

            // The handle under the mouse, nearest first.
            const auto mouse{ ImGui::GetMousePos() };
            auto best{ kBoxHandlePickRadius * kBoxHandlePickRadius };

            for ( core::i32 face{}; face < static_cast<core::i32>( kBoxFaceCount ); ++face ) {
                const auto position{ GetHandlePosition( *handles, face ) };

                if ( !position ) {
                    continue;
                }

                const auto dx{ position->x - mouse.x };
                const auto dy{ position->y - mouse.y };

                if ( dx * dx + dy * dy < best ) {
                    best = dx * dx + dy * dy;
                    mBoxHandleHovered = face;
                }
            }

            if ( mBoxHandleHovered < 0 ) {
                return false;
            }

            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );

            if ( !ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                return true;
            }

            const auto axis{ glm::normalize( core::float3{ handles->mWorld[GetFaceAxis( mBoxHandleHovered )] } ) };
            core::f32 grab{};

            if ( !GetClosestAxisParameter( core::float3{ handles->mWorld[3] }, axis, origin, ray, grab ) ) {
                return true;
            }

            const auto id{ static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) };
            drag = BoxHandleDrag{ .mActor = id, .mFace = mBoxHandleHovered, .mGrab = grab, .mStart = *handles };

            if ( handles->mVolume == HandleVolume::eProbeInfluence || handles->mVolume == HandleVolume::eProbeProxy ) {
                drag.mCapture = handles->mActor->GetComponent<scene::TransformComponent>().GetWorldTransform() *
                                core::float4{ actor.GetComponent<scene::ReflectionProbeComponent>().mCaptureOffset, 1.0f };
            }

            // The whole actor is recorded: the drag changes the volume's size as well as the pose.
            BeginGizmoUndo( id, true, "undo_scale" );
            return true;
        }

        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            drag = {};
            CommitGizmoUndo();
            mEditorState->mHasUnsavedChanges = true;
            return false;
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );

        const auto &start{ drag.mStart };
        const auto axisIndex{ GetFaceAxis( drag.mFace ) };
        const core::float3 startCentre{ start.mWorld[3] };
        const core::float3 worldAxis{ start.mWorld[axisIndex] };
        const auto scale{ glm::length( worldAxis ) };
        const auto axis{ worldAxis / scale };
        core::f32 now{};

        if ( scale <= 0.0f || !GetClosestAxisParameter( startCentre, axis, origin, ray, now ) ) {
            return true;
        }

        // Faces as distances from the start centre along the axis, in world units.
        const auto &io{ ImGui::GetIO() };
        const bool keepCentre{ io.KeyShift || start.mSphere };
        const auto sign{ GetFaceSign( drag.mFace ) };
        const auto half{ 0.5f * start.mSize[axisIndex] * scale };
        auto moved{ sign * half + ( now - drag.mGrab ) };
        auto opposite{ keepCentre ? -moved : -sign * half };

        // Ctrl snaps the extent to whole steps, measured from the side that stays.
        if ( io.KeyCtrl ) {
            const auto side{ moved >= opposite ? 1.0f : -1.0f };
            const auto extent{ glm::max( glm::round( glm::abs( moved - opposite ) / kBoxHandleSnapStep ), 1.0f ) * kBoxHandleSnapStep };
            moved = keepCentre ? side * 0.5f * extent : opposite + side * extent;
            opposite = keepCentre ? -moved : opposite;
        }

        const auto extent{ glm::max( glm::abs( moved - opposite ) / scale, kMinBoxSize ) };

        if ( start.mSphere ) {
            auto &probe{ actor.GetComponent<scene::ReflectionProbeComponent>() };
            ( start.mVolume == HandleVolume::eProbeProxy ? probe.mProxyRadius : probe.mInfluenceRadius ) = 0.5f * extent;
            probe.Sanitize();
            return true;
        }

        auto size{ start.mSize };
        size[axisIndex] = extent;

        auto world{ start.mWorld };
        world[3] = core::float4{ startCentre + axis * ( 0.5f * ( moved + opposite ) ), 1.0f };

        auto &transform{ actor.GetComponent<scene::TransformComponent>() };
        const auto parent{ transform.GetWorldTransform() * glm::inverse( transform.GetTransform() ) };

        // Its box is that of the world: the actor moves, but doesn't turn with it.
        if ( start.mVolume == HandleVolume::eNavigation ) {
            auto placed{ transform.GetWorldTransform() };
            placed[3] = world[3];
            transform.SetTransform( glm::inverse( parent ) * placed );

            auto &surface{ actor.GetComponent<scene::NavigationSurfaceComponent>() };
            surface.mSize = size;
            surface.Sanitize();
            return true;
        }

        transform.SetTransform( glm::inverse( parent ) * world );

        if ( start.mVolume == HandleVolume::eDecal ) {
            actor.GetComponent<scene::DecalComponent>().mSize = size;
            return true;
        }

        if ( start.mVolume == HandleVolume::eFog ) {
            actor.GetComponent<scene::FogComponent>().SetDimensions( size );
            return true;
        }

        if ( start.mVolume == HandleVolume::eSmoke ) {
            auto &smoke{ actor.GetComponent<scene::SmokeComponent>() };
            smoke.mSize = size;
            smoke.Sanitize();
            return true;
        }

        if ( start.mVolume == HandleVolume::eWeather ) {
            auto &weather{ actor.GetComponent<scene::WeatherComponent>() };
            weather.mSize = size;
            weather.Sanitize();
            return true;
        }

        if ( start.mVolume == HandleVolume::eProbeVolume ) {
            auto &volume{ actor.GetComponent<scene::ProbeVolumeComponent>() };
            volume.mSize = size;
            volume.Sanitize();
            return true;
        }

        // The probe's centre moves with its face, but not where it was captured.
        auto &probe{ actor.GetComponent<scene::ReflectionProbeComponent>() };
        ( start.mVolume == HandleVolume::eProbeProxy ? probe.mProxySize : probe.mInfluenceSize ) = size;
        probe.mCaptureOffset = core::float3{ glm::inverse( world ) * core::float4{ drag.mCapture, 1.0f } };
        probe.Sanitize();
        return true;
    }

    auto ViewportPanel::FindPath() const -> eastl::optional<EditedPath> {
        const auto &state{ *mEditorState };

        if ( !state.mActiveScene || !state.mActiveCamera || state.mRuntimeActive || state.mSelectedEntityIDs.size() != 1 ) {
            return eastl::nullopt;
        }

        auto *actor{ state.mActiveScene->FindByID( *state.mSelectedEntityIDs.begin() ) };

        if ( actor && actor->HasComponent<scene::SplineComponent>() ) {
            const auto &spline{ actor->GetComponent<scene::SplineComponent>() };
            return EditedPath{ .mActor = actor, .mPoints = spline.GetPoints(), .mIsSpline = true, .mIsClosed = spline.IsClosed() };
        }

        if ( !actor || !actor->HasComponent<scene::CloudComponent>() || actor->GetComponent<scene::CloudComponent>().GetPath().empty() ) {
            return eastl::nullopt;
        }

        EditedPath path{ .mActor = actor };

        for ( const auto &point: actor->GetComponent<scene::CloudComponent>().GetPath() ) {
            path.mPoints.push_back( { .mPosition = point } );
        }

        path.mCanGrow = path.mPoints.size() < renderer::kMaxCloudPathPoints;
        return path;
    }

    auto ViewportPanel::SetPath( const EditedPath &path ) -> void {
        if ( path.mIsSpline ) {
            path.mActor->GetComponent<scene::SplineComponent>().SetPoints( path.mPoints );
            return;
        }

        eastl::vector<core::float3> points{};

        for ( const auto &point: path.mPoints ) {
            points.push_back( point.mPosition );
        }

        path.mActor->GetComponent<scene::CloudComponent>().SetPath( points );
    }

    auto ViewportPanel::GetPathMiddle( const EditedPath &path, const core::usize point ) -> scene::SplinePoint {
        // On a spline the middle lies on its curve.
        if ( path.mIsSpline ) {
            return path.mActor->GetComponent<scene::SplineComponent>().Evaluate( static_cast<core::f32>( point ) + 0.5f );
        }

        return { .mPosition = ( path.mPoints[point].mPosition + path.mPoints[point + 1].mPosition ) * 0.5f };
    }

    auto ViewportPanel::DrawPath() -> void {
        const auto path{ FindPath() };

        if ( !path ) {
            return;
        }

        const auto world{ path->mActor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto viewProjection{ mEditorState->mActiveCamera->GetViewProjection() * world };
        const auto color{ imgui::GetColorU32( path->mIsSpline ? imgui::ThemeColor::eGizmoActive : imgui::ThemeColor::eVolume, path->mIsSpline ? kSplineOpacity : 1.0f ) };
        const auto activeColor{ imgui::GetColorU32( imgui::ThemeColor::eGizmoActive ) };
        const PathHandle active{ mPathDragPoint >= 0 ? PathHandle{ .mPoint = mPathDragPoint } : mPathHandleHovered };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        const auto drawHandle{ [&]( const core::float3 &local, core::i32 point, bool insert ) {
            if ( const auto position{ GetScreenPosition( core::float3{ world * core::float4{ local, 1.0f } } ) } ) {
                const bool highlighted{ active.mPoint == point && active.mInsert == insert };
                draw->AddCircleFilled( *position, insert ? kPathInsertRadius : kPathPointRadius, highlighted ? activeColor : color );
            }
        } };

        // A cloud's path is straight between its points; a spline is drawn as short pieces of its curve.
        eastl::vector<scene::SplinePoint> line{ path->mPoints };

        if ( path->mIsSpline ) {
            const auto &spline{ path->mActor->GetComponent<scene::SplineComponent>() };
            const auto pieces{ static_cast<core::u32>( spline.GetEnd() ) * kSplineSegments };
            line.clear();

            for ( core::u32 index{}; index <= pieces; ++index ) {
                line.push_back( spline.Evaluate( static_cast<core::f32>( index ) / static_cast<core::f32>( kSplineSegments ) ) );
            }
        }

        for ( core::usize index{ 1 }; index < line.size(); ++index ) {
            DrawClipSpaceLine( *draw, viewProjection * core::float4{ line[index - 1].mPosition, 1.0f }, viewProjection * core::float4{ line[index].mPosition, 1.0f }, color, kOverlayLineWidth );
        }

        const auto count{ static_cast<core::i32>( path->mPoints.size() ) };
        const auto stretches{ path->mIsClosed ? count : count - 1 };

        for ( core::i32 point{}; path->mCanGrow && point < stretches; ++point ) {
            drawHandle( GetPathMiddle( *path, static_cast<core::usize>( point ) ).mPosition, point, true );
        }

        for ( core::i32 point{}; point < count; ++point ) {
            drawHandle( path->mPoints[point].mPosition, point, false );
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::GetPathTarget( const EditedPath &path, const core::float3 &position ) const -> eastl::optional<core::float3> {
        core::float3 origin{};
        core::float3 direction{};

        if ( !GetCursorRay( origin, direction ) ) {
            return eastl::nullopt;
        }

        // Shift lifts a spline's point straight up and down.
        if ( path.mIsSpline && ImGui::GetIO().KeyShift ) {
            core::f32 height{};
            const core::float3 up{ 0.0f, 1.0f, 0.0f };
            return GetClosestAxisParameter( position, up, origin, glm::normalize( direction ), height ) ? eastl::optional{ position + up * height } : eastl::nullopt;
        }

        // Otherwise it lies on the terrain, if there is one under the mouse.
        for ( auto [entity, landscape, transform]: mEditorState->mActiveScene->GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent>().each() ) {
            const auto world{ landscape.GetWorldDescription() };
            const auto toWorld{ transform.GetWorldTransform() };
            const auto toLocal{ glm::inverse( toWorld ) };
            core::float3 hit{};

            if ( path.mIsSpline && renderer::IntersectTerrain( world, landscape.GetHeightmap(), core::float3{ toLocal * core::float4{ origin, 1.0f } },
                     core::float3{ toLocal * core::float4{ direction, 0.0f } }, hit ) ) {
                hit.y = GetHeightBelowPaths( landscape, ( core::float2{ hit.x, hit.z } - world.mOrigin ) / world.GetWorldSize() );
                return core::float3{ toWorld * core::float4{ hit, 1.0f } };
            }
        }

        // Or it stays at its height: a cloud's path has none of its own.
        if ( glm::abs( direction.y ) <= glm::epsilon<core::f32>() ) {
            return eastl::nullopt;
        }

        const auto travel{ ( position.y - origin.y ) / direction.y };
        return travel > 0.0f && travel * glm::length( direction ) < kPathReach ? eastl::optional{ origin + direction * travel } : eastl::nullopt;
    }

    auto ViewportPanel::UpdatePath() -> bool {
        auto path{ FindPath() };
        mPathHandleHovered = {};

        if ( !path || ImGuizmo::IsUsing() || mCursorTool == CursorTool::eLandscape || mCursorTool == CursorTool::eTiles ) {
            mPathDragPoint = -1;
            return false;
        }

        auto &points{ path->mPoints };
        const auto id{ static_cast<core::u64>( path->mActor->GetComponent<scene::TagComponent>().GetGuid() ) };
        const auto world{ path->mActor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto toWorld{ [&]( const core::float3 &local ) { return core::float3{ world * core::float4{ local, 1.0f } }; } };
        const auto count{ static_cast<core::i32>( points.size() ) };

        if ( mPathDragPoint >= count || mPathDragActor != id ) {
            mPathDragPoint = -1;
        }

        if ( mPathDragPoint < 0 ) {
            const bool available{ mSceneImageHovered && ImGui::IsWindowHovered() && !mPickingBlockedByOverlay && !ImGuizmo::IsOver() &&
                                  !ImGui::GetIO().KeyAlt && !ImGui::GetDragDropPayload() };

            if ( !available ) {
                return false;
            }

            // The handle under the mouse, nearest first; a point wins over a middle at the same distance.
            const auto mouse{ ImGui::GetMousePos() };
            auto best{ kBoxHandlePickRadius * kBoxHandlePickRadius };
            const auto test{ [&]( const core::float3 &local, core::i32 point, bool insert ) {
                if ( const auto position{ GetScreenPosition( toWorld( local ) ) } ) {
                    const auto dx{ position->x - mouse.x };
                    const auto dy{ position->y - mouse.y };

                    if ( dx * dx + dy * dy < best ) {
                        best = dx * dx + dy * dy;
                        mPathHandleHovered = { .mPoint = point, .mInsert = insert };
                    }
                }
            } };

            for ( core::i32 point{}; point < count; ++point ) {
                test( points[point].mPosition, point, false );
            }

            for ( core::i32 point{}; path->mCanGrow && point < ( path->mIsClosed ? count : count - 1 ); ++point ) {
                test( GetPathMiddle( *path, static_cast<core::usize>( point ) ).mPosition, point, true );
            }

            if ( mPathHandleHovered.mPoint < 0 ) {
                return false;
            }

            const auto [point, insert]{ mPathHandleHovered };
            ImGui::SetTooltip( "%s", MKT_LOC( insert ? "cloud_path_insert_hint" : path->mIsSpline ? "spline_point_hint" : "cloud_path_point_hint" ).c_str() );

            if ( !ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                return true;
            }

            BeginGizmoUndo( id, true, path->mIsSpline ? "undo_spline" : "undo_cloud_path" );

            if ( ImGui::GetIO().KeyCtrl && !insert && ( !path->mIsSpline || points.size() > scene::SplineComponent::kFewestPoints ) ) {
                points.erase( points.begin() + point );
                SetPath( *path );
                CommitGizmoUndo();
                mEditorState->mHasUnsavedChanges = true;
                return true;
            }

            if ( insert ) {
                const auto middle{ GetPathMiddle( *path, static_cast<core::usize>( point ) ) };
                points.insert( points.begin() + point + 1, middle );
                SetPath( *path );
            }

            mPathDragActor = id;
            mPathDragPoint = insert ? point + 1 : point;
            return true;
        }

        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            mPathDragPoint = -1;
            CommitGizmoUndo();
            mEditorState->mHasUnsavedChanges = true;
            return false;
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );

        if ( const auto target{ GetPathTarget( *path, toWorld( points[mPathDragPoint].mPosition ) ) }; target && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            points[mPathDragPoint].mPosition = core::float3{ glm::inverse( world ) * core::float4{ *target, 1.0f } };
            SetPath( *path );
        }

        return true;
    }

    auto ViewportPanel::FindWaterArrows() const -> eastl::optional<WaterArrows> {
        const auto &state{ *mEditorState };

        if ( !state.mActiveScene || !state.mActiveCamera || state.mRuntimeActive || state.mSelectedEntityIDs.size() != 1 ) {
            return eastl::nullopt;
        }

        auto *actor{ state.mActiveScene->FindByID( state.mSelectedEntityIDs.front() ) };

        if ( !actor || !actor->HasComponent<scene::WaterSimulationComponent>() || !actor->HasComponent<scene::WaterRenderComponent>() ) {
            return eastl::nullopt;
        }

        const auto &water{ actor->GetComponent<scene::WaterRenderComponent>() };
        const auto &simulation{ actor->GetComponent<scene::WaterSimulationComponent>() };

        // A river's waves go with its current.
        if ( water.GetShape() != scene::WaterShape::ePlane || simulation.GetType() != scene::WaterSimulationType::eFastFourierTransform ) {
            return eastl::nullopt;
        }

        const auto world{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto &settings{ simulation.GetFftSettings() };
        const auto size{ water.GetPlaneDimensions() };
        const auto eye{ state.mActiveCamera->GetPosition() };
        WaterArrows arrows{ .mActor = actor, .mOrigin = core::float3{ world * core::float4{ size.x * 0.5f, 0.0f, size.y * 0.5f, 1.0f } } };

        // An ocean has no middle: the arrows stand where the camera looks at it.
        if ( water.GetAppearance().mInfiniteOcean ) {
            const auto forward{ glm::normalize( state.mActiveCamera->GetTargetForward() ) };
            const auto level{ core::float3{ world[3] }.y };
            const auto travel{ glm::abs( forward.y ) > glm::epsilon<core::f32>() ? ( level - eye.y ) / forward.y : -1.0f };

            if ( travel <= 0.0f || travel > kWaterArrowReach ) {
                return eastl::nullopt;
            }

            arrows.mOrigin = eye + forward * travel;
        }

        const auto length{ kWaterArrowLength * glm::distance( eye, arrows.mOrigin ) };
        const auto getTip{ [&]( const core::f32 degrees ) {
            const auto angle{ glm::radians( degrees ) };
            const core::float3 direction{ world * core::float4{ glm::cos( angle ), 0.0f, glm::sin( angle ), 0.0f } };
            return arrows.mOrigin + glm::normalize( direction ) * length;
        } };

        if ( !settings.mUseWorldWind ) {
            arrows.mArrows.push_back( { .mTip = getTip( settings.mWindDirection ), .mKey = "water_arrow_wind" } );
        }

        if ( settings.mSpectrum != scene::WaterSpectrumType::ePhillips && settings.mSwellHeight > 0.0f ) {
            arrows.mArrows.push_back( { .mTip = getTip( settings.mSwellDirection ), .mKey = "water_arrow_swell", .mIsSwell = true } );
        }

        return arrows;
    }

    auto ViewportPanel::DrawWaterArrows() -> void {
        const auto arrows{ FindWaterArrows() };

        if ( !arrows ) {
            return;
        }

        const auto &viewProjection{ mEditorState->mActiveCamera->GetViewProjection() };
        const auto active{ mWaterArrowDragged >= 0 ? mWaterArrowDragged : mWaterArrowHovered };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        for ( core::i32 index{}; index < static_cast<core::i32>( arrows->mArrows.size() ); ++index ) {
            const auto &arrow{ arrows->mArrows[index] };
            const auto color{ imgui::GetColorU32( index == active ? imgui::ThemeColor::eGizmoActive : arrow.mIsSwell ? imgui::ThemeColor::eVolume : imgui::ThemeColor::eFrustum ) };
            const auto along{ arrow.mTip - arrows->mOrigin };
            const core::float3 side{ -along.z, 0.0f, along.x };
            const auto drawLine{ [&]( const core::float3 &from, const core::float3 &to ) {
                DrawClipSpaceLine( *draw, viewProjection * core::float4{ from, 1.0f }, viewProjection * core::float4{ to, 1.0f }, color, kOverlayLineWidth );
            } };

            drawLine( arrows->mOrigin, arrow.mTip );
            drawLine( arrow.mTip, arrow.mTip + ( side * 0.5f - along ) * kWaterArrowHead );
            drawLine( arrow.mTip, arrow.mTip - ( side * 0.5f + along ) * kWaterArrowHead );

            if ( const auto tip{ GetScreenPosition( arrow.mTip ) } ) {
                draw->AddCircleFilled( *tip, kPathPointRadius, color );
                draw->AddText( { tip->x + kPathPointRadius * 2.0f, tip->y - ImGui::GetTextLineHeight() * 0.5f }, color, MKT_LOC( arrow.mKey ).c_str() );
            }
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::UpdateWaterArrows() -> bool {
        const auto arrows{ FindWaterArrows() };
        mWaterArrowHovered = -1;

        if ( !arrows || ImGuizmo::IsUsing() || mCursorTool == CursorTool::eLandscape || mCursorTool == CursorTool::eTiles || mWaterArrowDragged >= static_cast<core::i32>( arrows->mArrows.size() ) ) {
            mWaterArrowDragged = -1;
            return false;
        }

        if ( mWaterArrowDragged < 0 ) {
            const bool isAvailable{ mSceneImageHovered && ImGui::IsWindowHovered() && !mPickingBlockedByOverlay && !ImGuizmo::IsOver() &&
                                    !ImGui::GetIO().KeyAlt && !ImGui::GetDragDropPayload() };
            const auto mouse{ ImGui::GetMousePos() };

            for ( core::i32 index{}; isAvailable && index < static_cast<core::i32>( arrows->mArrows.size() ); ++index ) {
                const auto tip{ GetScreenPosition( arrows->mArrows[index].mTip ) };

                if ( tip && glm::distance( core::float2{ tip->x, tip->y }, core::float2{ mouse.x, mouse.y } ) < kBoxHandlePickRadius ) {
                    mWaterArrowHovered = index;
                }
            }

            if ( mWaterArrowHovered < 0 ) {
                return false;
            }

            ImGui::SetTooltip( "%s", MKT_LOC( "water_arrow_hint" ).c_str() );

            if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                BeginGizmoUndo( static_cast<core::u64>( arrows->mActor->GetComponent<scene::TagComponent>().GetGuid() ), true, "undo_water_direction" );
                mWaterArrowDragged = mWaterArrowHovered;
            }

            return true;
        }

        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            mWaterArrowDragged = -1;
            CommitGizmoUndo();
            mEditorState->mHasUnsavedChanges = true;
            return false;
        }

        core::float3 origin{};
        core::float3 direction{};

        // The arrow points at where the mouse meets the water.
        if ( GetCursorRay( origin, direction ) && glm::abs( direction.y ) > glm::epsilon<core::f32>() ) {
            const auto travel{ ( arrows->mOrigin.y - origin.y ) / direction.y };
            const auto world{ arrows->mActor->GetComponent<scene::TransformComponent>().GetWorldTransform() };
            const core::float3 local{ glm::inverse( world ) * core::float4{ origin + direction * travel - arrows->mOrigin, 0.0f } };

            if ( travel > 0.0f && ( local.x != 0.0f || local.z != 0.0f ) ) {
                auto &simulation{ arrows->mActor->GetComponent<scene::WaterSimulationComponent>() };
                auto settings{ simulation.GetFftSettings() };
                auto &angle{ arrows->mArrows[mWaterArrowDragged].mIsSwell ? settings.mSwellDirection : settings.mWindDirection };
                angle = glm::degrees( glm::atan( local.z, local.x ) );
                simulation.SetFftSettings( settings );
            }
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
        return true;
    }

    auto ViewportPanel::GetCursorRay( core::float3 &origin, core::float3 &direction ) const -> bool {
        const auto mouse{ ImGui::GetMousePos() };
        return GetScreenRay( { mouse.x, mouse.y }, origin, direction );
    }

    auto ViewportPanel::GetScreenRay( const core::float2 &point, core::float3 &origin, core::float3 &direction ) const -> bool {
        const auto *camera{ mEditorState->mActiveCamera };

        if ( !camera || mViewport.mWidth <= 0.0f || mViewport.mHeight <= 0.0f ) {
            return false;
        }

        const core::float4 image{ mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
        const core::float2 cursor{ point.x, mViewport.mY + mViewport.mHeight - ( point.y - mViewport.mY ) };
        const auto nearPoint{ glm::unProjectZO( core::float3{ cursor, 0.0f }, camera->GetViewMatrix(), camera->GetProjection(), image ) };
        const auto farPoint{ glm::unProjectZO( core::float3{ cursor, 1.0f }, camera->GetViewMatrix(), camera->GetProjection(), image ) };

        origin = nearPoint;
        direction = farPoint - nearPoint;
        return glm::dot( direction, direction ) > 0.0f;
    }

    auto ViewportPanel::FindPlaceAt( const core::float2 &point ) const -> core::double3 {
        ViewRay ray{ .mIsParallel = mEditorState->mActiveCamera && mEditorState->mActiveCamera->IsOrthographic() };

        if ( !mEditorState->mActiveScene || !GetScreenRay( point, ray.mOrigin, ray.mDirection ) ) {
            return {};
        }

        // What is dragged stands under the mouse itself.
        const auto dragged{ mEditorState->mDraggedActor };
        return FindPlace( *mEditorState->mActiveScene, ray, dragged != 0 ? CollectActorTree( *mEditorState->mActiveScene, dragged ) : eastl::vector<core::u64>{} );
    }

    auto ViewportPanel::FindPlaceInView() const -> core::double3 {
        return FindPlaceAt( { mViewport.mX + mViewport.mWidth * 0.5f, mViewport.mY + mViewport.mHeight * 0.5f } );
    }

    // What the Content Browser can drop into the scene, at the place under the mouse; with Shift at the world's origin.
    auto ViewportPanel::AcceptAssetDrop() -> void {
        static constexpr eastl::array<core::cstr, 5> kPayloads{ "CONTENT_BROWSER_TEXT_MODEL", "CONTENT_BROWSER_TEXT_PREFAB", "CONTENT_BROWSER_VIDEO", kAudioDragPayload, kSpriteSheetDragPayload };

        // The thing itself replaces its picture at the mouse.
        const ImGuiDragDropFlags flags{ ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect |
                                        ( mIsDropShown ? ImGuiDragDropFlags_AcceptNoPreviewTooltip : ImGuiDragDropFlags_None ) };

        for ( const auto type: kPayloads ) {
            const auto *payload{ ImGui::AcceptDragDropPayload( type, flags ) };

            if ( !payload || !payload->Data || payload->DataSize <= 1 || core::as<core::cstr>( payload->Data )[payload->DataSize - 1] != '\0' ) {
                continue;
            }

            const auto &io{ ImGui::GetIO() };

            // Finding the surface goes through the scene's triangles, so only when the mouse has moved.
            if ( !mDropPlaceBefore || payload->IsDelivery() || io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f ) {
                mDropPlaceBefore = FindPlaceAt( { io.MousePos.x, io.MousePos.y } );
            }

            mDropPlace = io.KeyShift ? core::double3{} : *mDropPlaceBefore;

            const filesystem::Path file{ core::as<core::cstr>( payload->Data ) };

            if ( payload->IsDelivery() ) {
                mEditorState->mCommands.mPlaceAsset( file, *mDropPlace );
            }
            else {
                mIsDropShown = mEditorState->mCommands.mPreviewAsset( file, *mDropPlace );
            }
        }
    }

    // A ring on the ground where the dragged thing would land, until it is to be seen itself.
    auto ViewportPanel::DrawDropMarker() -> void {
        static constexpr core::usize kSegments{ 48 };
        static constexpr core::f32 kRadiusShare{ 0.03f }; /**< of the distance, so that it always looks as large */
        static constexpr core::f32 kThickness{ 2.0f };

        if ( !mDropPlace || !mEditorState->mActiveScene || !mEditorState->mActiveCamera ) {
            mDropPlaceBefore.reset();
            mIsDropShown = false;
            return;
        }

        if ( mIsDropShown ) {
            return;
        }

        const auto view{ GetModalTransformView() };
        const core::float3 center{ *mDropPlace - mEditorState->mActiveScene->GetOrigin() };
        const auto &camera{ *mEditorState->mActiveCamera };
        const auto radius{ kRadiusShare * ( camera.IsOrthographic() ? camera.GetOrthographicHeight() : glm::distance( camera.GetPosition(), center ) ) };
        eastl::array<ImVec2, kSegments> ring{};

        for ( core::usize index{}; index < kSegments; ++index ) {
            const auto angle{ glm::two_pi<core::f32>() * core::as<core::f32>( index ) / core::as<core::f32>( kSegments ) };
            core::float2 point{};

            if ( !ProjectToScreen( view, center + core::float3{ glm::cos( angle ), 0.0f, glm::sin( angle ) } * radius, point ) ) {
                return;
            }

            ring[index] = { point.x, point.y };
        }

        const auto color{ imgui::GetColorU32( imgui::ThemeColor::eSnapSource ) };
        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );
        draw.AddPolyline( ring.data(), core::as<int>( ring.size() ), color, kThickness, ImDrawFlags_Closed );

        if ( core::float2 point{}; ProjectToScreen( view, center, point ) ) {
            draw.AddCircleFilled( { point.x, point.y }, kThickness * 1.5f, color );
        }

        draw.PopClipRect();
    }

    // Moves a decal onto a surface: centred on the hit, projecting into it, its image upright as the
    // camera sees it. Its scale is kept; a parented decal keeps its parent.
    auto ViewportPanel::PlaceDecal( scene::Actor &actor, const SurfaceHit &hit ) -> void {
        const auto *camera{ mEditorState->mActiveCamera };
        auto &transform{ actor.GetComponent<scene::TransformComponent>() };
        const auto &view{ camera->GetViewMatrix() };
        const core::float3 right{ view[0][0], view[1][0], view[2][0] };
        const auto rotation{ GetSurfaceRotation( hit.mNormal, right ) };
        const auto world{ glm::translate( core::float4x4{ 1.0f }, hit.mPosition ) * glm::mat4_cast( rotation ) *
                          glm::scale( core::float4x4{ 1.0f }, transform.GetScale() ) };

        // The parent's world transform, from the actor's own world and local ones.
        const auto parent{ transform.GetWorldTransform() * glm::inverse( transform.GetTransform() ) };
        const auto id{ static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) };

        BeginGizmoUndo( id, false, "undo_move" );
        transform.SetTransform( glm::inverse( parent ) * world );
        CommitGizmoUndo();
        mEditorState->mHasUnsavedChanges = true;
    }

    // "Place on surface" ( DecalInspector ): the next click on a surface moves the decal there.
    // True while it waits, so the click does not also select.
    auto ViewportPanel::UpdateDecalPlacement() -> bool {
        auto &id{ mEditorState->mDecalPlacementID };

        if ( id == 0 ) {
            return false;
        }

        auto *scene{ mEditorState->mActiveScene };
        auto *actor{ scene ? scene->FindByID( id ) : nullptr };

        if ( !actor || !actor->HasComponent<scene::DecalComponent>() || mEditorState->mRuntimeActive || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            id = 0;
            return false;
        }

        const bool available{ mSceneImageHovered && ImGui::IsWindowHovered() && !mPickingBlockedByOverlay && !ImGui::GetIO().KeyAlt &&
                              !ImGui::GetDragDropPayload() };

        if ( !available ) {
            return true;
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        core::float3 origin{};
        core::float3 direction{};

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && GetCursorRay( origin, direction ) ) {
            if ( const auto hit{ PickSurface( *scene, origin, direction, glm::length( direction ) ) } ) {
                PlaceDecal( *actor, *hit );
                id = 0;
            }
        }

        return true;
    }

    // Puts a point of a surface in a camera's focus, in the way the camera focuses.
    static auto FocusOn( scene::World &world, scene::Actor &actor, const SurfaceHit &hit ) -> void {
        auto &camera{ actor.GetComponent<scene::CameraComponent>().GetCamera() };
        auto settings{ camera.GetDepthOfFieldSettings() };
        auto &focus{ settings.mFocus };

        const auto pose{ scene::Camera::ExtractRenderPose( actor.GetComponent<scene::TransformComponent>().GetWorldTransform() ) };
        const auto point{ glm::inverse( pose ) * core::float4{ hit.mPosition, 1.0f } };

        switch ( focus.mMode ) {
            case scene::CameraFocusMode::eActor:
                if ( const auto *target{ world.FindByHandle( hit.mEntity ) } ) {
                    const auto place{ target->GetComponent<scene::TransformComponent>().GetWorldTransform() };
                    focus.mActor = target->GetComponent<scene::TagComponent>().GetGuid();
                    focus.mJoint.clear();
                    focus.mOffset = glm::inverse( place ) * core::float4{ hit.mPosition, 1.0f };
                }
                break;
            case scene::CameraFocusMode::eScreen:
                if ( const auto clip{ camera.GetProjection() * point }; clip.w > 0.0f ) {
                    focus.mScreenPoint = core::float2{ clip.x, -clip.y } / clip.w * 0.5f + 0.5f;
                }
                break;
            default:
                // The view looks along -Z. A point behind the camera can't be in focus.
                if ( point.z < 0.0f ) {
                    settings.mFocusDistance = -point.z;
                }
                break;
        }

        camera.SetDepthOfFieldSettings( settings );
    }

    // The Inspector's pipette beside a camera's focus: the next click on a surface is in focus.
    // True while it waits, so the click does not also select.
    auto ViewportPanel::UpdateFocusPick() -> bool {
        auto &id{ mEditorState->mFocusPickID };

        if ( id == 0 ) {
            return false;
        }

        auto *scene{ mEditorState->mActiveScene };
        auto *actor{ scene ? scene->FindByID( id ) : nullptr };

        if ( !actor || !actor->HasComponent<scene::CameraComponent>() || !actor->GetComponent<scene::CameraComponent>().HasCamera() ||
             mEditorState->mRuntimeActive || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            id = 0;
            return false;
        }

        const bool available{ mSceneImageHovered && ImGui::IsWindowHovered() && !mPickingBlockedByOverlay && !ImGui::GetIO().KeyAlt &&
                              !ImGui::GetDragDropPayload() };

        if ( !available ) {
            return true;
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        core::float3 origin{};
        core::float3 direction{};

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && GetCursorRay( origin, direction ) ) {
            if ( const auto hit{ PickSurface( *scene, origin, direction, glm::length( direction ) ) } ) {
                FocusOn( *scene, *actor, *hit );
                mEditorState->mHasUnsavedChanges = true;
                id = 0;
            }
        }

        return true;
    }

    // A decal asset dropped on the scene: a new decal actor on the surface under the cursor, or in
    // front of the camera when there is none.
    auto ViewportPanel::DropDecal( const filesystem::Path &asset ) -> void {
        auto *scene{ mEditorState->mActiveScene };

        if ( !scene || mEditorState->mRuntimeActive ) {
            return;
        }

        auto *actor{ scene->CreateActor( asset.GetStem() ) };

        if ( !actor ) {
            return;
        }

        auto &decal{ actor->AddComponent<scene::DecalComponent>() };
        decal.mAsset = asset;

        core::float3 origin{};
        core::float3 direction{};

        if ( GetCursorRay( origin, direction ) ) {
            const auto hit{ PickSurface( *scene, origin, direction, glm::length( direction ) ) };
            const SurfaceHit fallback{ .mPosition = origin + glm::normalize( direction ) * kDecalDropDistance, .mNormal = -glm::normalize( direction ) };
            const auto &target{ hit ? *hit : fallback };
            const auto &view{ mEditorState->mActiveCamera->GetViewMatrix() };
            const auto rotation{ GetSurfaceRotation( target.mNormal, core::float3{ view[0][0], view[1][0], view[2][0] } ) };

            actor->GetComponent<scene::TransformComponent>().SetTransform(
                glm::translate( core::float4x4{ 1.0f }, target.mPosition ) * glm::mat4_cast( rotation ) );
        }

        RecordCreatedActor( *mEditorState, *actor );
        mEditorState->SelectEntity( actor );
        mEditorState->mHasUnsavedChanges = true;
    }

    auto ViewportPanel::CancelPicking() -> void {
        mBoxActive = false;
        mBoxScene = nullptr;
        mBoxDragged = mPickRectangle = mPickAppend = false;

        mAnimationDropPath = {};
        mAnimationDropWorld = {};
        mPickForAnimation = false;
        mTexturePickPending = mPickForTexture = false;
        mMaterialPickPending = mPickForMaterial = mMaterialDelivered = false;

        if ( mEditorState->mEditorRenderer ) {
            SetHoverHighlight( *mEditorState->mEditorRenderer, 0 );
        }

        mPickScene = nullptr;
        mPickForContext = false;
        mContextReady = false;
        mRightMouseGesture = RightMouseGesture::eIdle;

        if ( mEditorState->mEditorRenderer ) {
            GetPicking( *mEditorState->mEditorRenderer ).CancelPick();
        }
    }

    // Clicks closer than this to each other are on the same spot, in points.
    static constexpr core::f32 kPickStackDistance{ 4.0f };

    auto ViewportPanel::RequestStackedPick( const renderer::ReadPixelViewportInfo &viewport ) -> bool {
        const auto *camera{ mEditorState->mActiveCamera };
        const auto view{ camera ? camera->GetViewProjection() : core::float4x4{ 1.0f } };
        const core::float2 moved{ viewport.mX - mPickStackViewport.mX, viewport.mY - mPickStackViewport.mY };
        const bool repeated{ mPickStackScene == mEditorState->mActiveScene && mPickStackRevision == mEditorState->GetRevision() &&
                             mPickStackView == view && glm::length( moved ) <= kPickStackDistance };

        if ( !repeated || mPickParent ) {
            mPickStack.clear();
        }

        mPickStackViewport = viewport;
        mPickStackView = view;
        mPickStackScene = mEditorState->mActiveScene;
        return GetPicking( *mEditorState->mEditorRenderer ).RequestPick( viewport, mPickStack );
    }

    auto ViewportPanel::UpdatePickStack( core::u32 hit ) -> bool {
        if ( mPickForContext || mPickAppend || mPickParent ) {
            mPickStack.clear();
            return true;
        }

        if ( hit == 0 ) {
            const bool restart{ !mPickStack.empty() };
            mPickStack.clear();
            return !restart || !GetPicking( *mEditorState->mEditorRenderer ).RequestPick( mPickStackViewport );
        }

        mPickStack.push_back( hit );

        // With roots selected as a whole, the next click leaves the whole model behind.
        if ( mEditorState->mViewSettings.mSelectRoot ) {
            const auto *root{ mEditorState->mActiveScene->FindByID( hit ) };

            while ( root && root->GetComponent<scene::RelationComponent>().GetParent() ) {
                root = mEditorState->mActiveScene->FindByID( *root->GetComponent<scene::RelationComponent>().GetParent() );
            }

            if ( root ) {
                const auto tree{ CollectActorTree( *mEditorState->mActiveScene, root->GetComponent<scene::TagComponent>().GetGuid() ) };
                mPickStack.insert( mPickStack.end(), tree.begin(), tree.end() );
            }
        }

        return true;
    }

    auto ViewportPanel::ApplyPickingResult() -> void {
        // Apply a GPU picking result only if it is still relevant.
        if ( mEditorState->mEditorRenderer ) {
            if ( auto result{ GetPicking( *mEditorState->mEditorRenderer ).GetPickResult() };
                result &&
                mEditorState->mActiveScene &&
                mPickScene == mEditorState->mActiveScene &&
                mPickRevision == mEditorState->GetRevision() ) {
                auto *selected{ *result ? mEditorState->mActiveScene->FindByID( *result ) : nullptr };
                if ( mPickForAnimation ) {
                    const auto path{ mAnimationDropPath };
                    mAnimationDropPath = {};
                    mAnimationDropWorld = {};
                    mPickForAnimation = false;
                    mPickScene = nullptr;
                    if ( selected ) {
                        ApplyActorAnimationDrop( *mEditorState, selected->GetComponent<scene::TagComponent>().GetGuid(), path );
                    }
                    else {
                        mEditorState->mAnimationAssignments.SetMessage( "Drop the animation onto a character." );
                    }
                    return;
                }
                if ( mPickForMaterial ) {
                    mMaterialPickPending = mPickForMaterial = false;
                    mMaterialTargetID = selected && selected->HasComponent<scene::MeshComponent>() ? *result : 0;
                    const auto *payload{ ImGui::GetDragDropPayload() };
                    const bool dragging{ payload && payload->IsDataType( "CONTENT_BROWSER_TEXT_MATERIAL" ) };
                    SetHoverHighlight( *mEditorState->mEditorRenderer, !mMaterialDelivered && dragging ? mMaterialTargetID : 0 );
                    if ( mMaterialDelivered ) {
                        mMaterialDelivered = false;
                        mOpenMaterialPopup = true;
                    }
                    return;
                }

                if ( mPickForTexture ) {
                    mTexturePickPending = false;
                    mPickForTexture = false;
                    mTextureTargetID = selected && selected->HasComponent<scene::MeshComponent>() ? *result : 0;
                    SetHoverHighlight( *mEditorState->mEditorRenderer, mTextureDelivered ? 0 : mTextureTargetID );
                    if ( mTextureDelivered ) {
                        mOpenTexturePopup = true;
                    }
                    return;
                }

                if ( mPickRectangle ) {
                    mPickRectangle = false;

                    // Only visible ID pixels contribute; projected origins bypass depth testing.
                    const auto ids{ GetPicking( *mEditorState->mEditorRenderer ).ReadSelectionRectangle( mPendingRectangleFirst, mPendingRectangleLast ) };
                    eastl::vector<core::u64> selection{};
                    for ( const auto id: ids ) {
                        auto *entity{ mEditorState->mActiveScene->FindByID( id ) };
                        if ( mEditorState->mViewSettings.mSelectRoot ) {
                            while ( entity && entity->GetComponent<scene::RelationComponent>().GetParent() ) {
                                entity = mEditorState->mActiveScene->FindByID( *entity->GetComponent<scene::RelationComponent>().GetParent() );
                            }
                        }

                        if ( entity ) {
                            selection.push_back( entity->GetComponent<scene::TagComponent>().GetGuid() );
                        }
                    }

                    mEditorState->SelectEntities( selection, mPickAppend );
                    return;
                }


                if ( !UpdatePickStack( *result ) ) {
                    return;
                }

                if ( mPickParent && selected ) {
                    // Double-click promotes the hit mesh by one hierarchy level.
                    // Keep roots selected when there is no parent to resolve.
                    const auto parentID{ selected->GetComponent<scene::RelationComponent>().GetParent() };

                    if ( parentID ) {
                        if ( auto *parent{ mEditorState->mActiveScene->FindByID( *parentID ) } ) {
                            selected = parent;
                        }
                    }
                }
                else if ( mEditorState->mViewSettings.mSelectRoot ) {
                    while ( selected && selected->GetComponent<scene::RelationComponent>().GetParent() ) {
                        auto *parent{ mEditorState->mActiveScene->FindByID( *selected->GetComponent<scene::RelationComponent>().GetParent() ) };

                        if ( !parent || parent == selected ) {
                            break;
                        }

                        selected = parent;
                    }
                }

                if ( mPickAppend && !mPickForContext ) {
                    mEditorState->SelectEntities( selected ? eastl::vector<core::u64>{ selected->GetComponent<scene::TagComponent>().GetGuid() } : eastl::vector<core::u64>{}, true );
                }
                else {
                    mEditorState->SelectEntity( selected );
                }

                mPickStackRevision = mEditorState->GetRevision();

                if ( mPickForContext ) {
                    mContextEntityID = selected ? selected->GetComponent<scene::TagComponent>().GetGuid() : 0;
                    mContextScene = mEditorState->mActiveScene;
                    mContextReady = true;
                }
            }
        }
    }
    
    auto ViewportPanel::SetCursorTool( CursorTool tool ) -> void {
        if ( mCursorTool == tool ) {
            return;
        }

        ReleaseSoftBodyGrab();
        CancelPicking();

        mPanDepth.reset();
        mBoxHandleHovered = -1;
        mPathHandleHovered = {};
        mWaterArrowHovered = -1;

        mBoxOpacity = 0.0f;
        if ( mCursorTool == CursorTool::eLandscape ) {
            ReleaseTerrainStroke();
        }

        if ( tool == CursorTool::eLandscape && mEditorState->mTerrainTool.mMode == TerrainEditMode::eManage ) {
            mEditorState->mTerrainTool.mMode = TerrainEditMode::eSculpt;
        }

        if ( mCursorTool == CursorTool::eTiles ) {
            ReleaseTileStroke();
        }

        mEditorState->mTerrainTool.mEnabled = tool == CursorTool::eLandscape;
        mEditorState->mTileTool.mEnabled = tool == CursorTool::eTiles;
        mCursorTool = tool;
    }

    auto ViewportPanel::UpdateCursorTool() -> void {
        switch ( mCursorTool ) {
            case CursorTool::eSelect:
                UpdatePicking();
                break;
            case CursorTool::ePan:
                UpdatePan();
                break;
            case CursorTool::eGrabSoftBody:
                UpdateSoftBodyTool();
                break;
            case CursorTool::eLandscape:
                UpdateTerrainTool();
                break;
            case CursorTool::eTiles:
                UpdateTileTool();
                break;
        }
    }

    auto ViewportPanel::ReleaseTerrainStroke() -> void {
        mEditorState->mTerrainGesture.End( *mEditorState );

        if ( mTerrainBrushInputID && ImGui::GetActiveID() == mTerrainBrushInputID ) {
            ImGui::ClearActiveID();
        }
    }

    auto ViewportPanel::ReleaseTileStroke() -> void {
        mEditorState->mTileGesture.End( *mEditorState );

        if ( mTileInputID && ImGui::GetActiveID() == mTileInputID ) {
            ImGui::ClearActiveID();
        }
    }

    auto ViewportPanel::UpdateTileTool() -> void {
        auto &tool{ mEditorState->mTileTool };
        auto &gesture{ mEditorState->mTileGesture };
        auto *scene{ mEditorState->mActiveScene };
        auto *tilemap{ mEditorState->GetCurrentTilemap() };

        if ( ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            SetCursorTool( CursorTool::eSelect );
            return;
        }

        if ( !tilemap || scene->IsPlaying() || scene->IsSimulating() ) {
            ReleaseTileStroke();
            return;
        }

        const auto &io{ ImGui::GetIO() };
        const bool released{ !ImGui::IsMouseDown( ImGuiMouseButton_Left ) || io.AppFocusLost };
        const bool navigating{ ImGui::IsMouseDown( ImGuiMouseButton_Right ) || ImGui::IsMouseDown( ImGuiMouseButton_Middle ) || io.KeyAlt };

        // Undo changes the map under the brush.
        if ( released || navigating || ( io.KeyCtrl && ( ImGui::IsKeyPressed( ImGuiKey_Z ) || ImGui::IsKeyPressed( ImGuiKey_Y ) ) ) ) {
            ReleaseTileStroke();
        }

        mTileInputID = ImGui::GetID( "##TileInput" );
        const bool ownsInput{ ImGui::GetActiveID() == mTileInputID };
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay &&
                              ImGui::IsWindowHovered( ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) &&
                              ( !IsViewportWidgetActive() || ownsInput ) && !ImGui::GetDragDropPayload() &&
                              !navigating && !io.AppFocusLost };

        if ( ( !available && !ownsInput ) || mViewport.mWidth <= 0 || mViewport.mHeight <= 0 ) {
            return;
        }

        const auto cursorPosition{ ImGui::GetCursorPos() };
        ImGui::SetCursorScreenPos( { mViewport.mX, mViewport.mY } );
        ImGui::InvisibleButton( "##TileInput", { mViewport.mWidth, mViewport.mHeight }, ImGuiButtonFlags_MouseButtonLeft );
        const bool isActive{ ImGui::IsItemActive() };
        ImGui::SetCursorPos( cursorPosition );
        ImGui::Dummy( { 0, 0 } );

        const auto cell{ available ? FindTileUnderMouse( *tilemap ) : eastl::nullopt };

        if ( !cell ) {
            return;
        }

        const bool isPicking{ io.KeyCtrl || tool.mTool == TileTool::ePicker };

        if ( isActive && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            if ( isPicking ) {
                PickTile( tool, tilemap->GetComponent<scene::TilemapComponent>(), *cell );
            }
            else {
                gesture.Begin( *mEditorState, *tilemap, *cell, io.KeyShift );
            }
        }
        else if ( isActive && !released ) {
            gesture.Update( *mEditorState, *cell );
        }

        DrawTileCursor( *tilemap, *cell, isPicking || io.KeyShift || tool.mTool == TileTool::eEraser );

        if ( isActive && gesture.GetProblem() ) {
            ImGui::SetTooltip( "%s", MKT_LOC( gesture.GetProblem() ).c_str() );
        }
    }

    auto ViewportPanel::FindTileUnderMouse( const scene::Actor &tilemap ) const -> eastl::optional<core::int2> {
        float3 origin{};
        float3 direction{};
        const auto toWorld{ tilemap.GetComponent<scene::TransformComponent>().GetWorldTransform() };

        if ( !GetCursorRay( origin, direction ) || glm::abs( glm::determinant( toWorld ) ) < glm::epsilon<f32>() ) {
            return eastl::nullopt;
        }

        // The tiles lie on the actor's XY plane.
        const auto toLocal{ glm::inverse( toWorld ) };
        const float3 start{ toLocal * float4{ origin, 1.0f } };
        const float3 way{ toLocal * float4{ direction, 0.0f } };
        const auto distance{ way.z != 0.0f ? -start.z / way.z : -1.0f };

        if ( distance < 0.0f ) {
            return eastl::nullopt;
        }

        const auto place{ float2{ start + way * distance } / tilemap.GetComponent<scene::TilemapComponent>().mCellSize };
        return core::int2{ glm::floor( place ) };
    }

    // The map's border and its cells, and the brush's tiles where they would go.
    auto ViewportPanel::DrawTileCursor( const scene::Actor &tilemap, const core::int2 &cell, const bool isErasing ) const -> void {
        static constexpr i32 kMostGridLines{ 256 };
        static constexpr f32 kGridOpacity{ 0.18f };
        static constexpr f32 kBorderOpacity{ 0.6f };
        static constexpr f32 kGhostOpacity{ 0.7f };

        const auto &map{ tilemap.GetComponent<scene::TilemapComponent>() };
        const auto transform{ mEditorState->mActiveCamera->GetViewProjection() * tilemap.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto getClip{ [&]( const float2 &corner ) { return transform * float4{ corner * map.mCellSize, 0.0f, 1.0f }; } };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        const auto drawLine{ [&]( const float2 &from, const float2 &to, const f32 opacity, const f32 width ) {
            DrawClipSpaceLine( *draw, getClip( from ), getClip( to ), imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, opacity ), width );
        } };
        const auto drawBox{ [&]( const float2 &low, const float2 &high, const f32 opacity, const f32 width ) {
            drawLine( low, { high.x, low.y }, opacity, width );
            drawLine( { high.x, low.y }, high, opacity, width );
            drawLine( high, { low.x, high.y }, opacity, width );
            drawLine( { low.x, high.y }, low, opacity, width );
        } };

        const float2 first{ map.mFirstCell };
        const core::int2 mapSize{ map.GetWidth(), map.GetHeight() };
        const auto end{ first + float2{ mapSize } };

        if ( mapSize.x > 0 && mapSize.y > 0 ) {
            for ( i32 column{ 1 }; column < mapSize.x && mapSize.x <= kMostGridLines; ++column ) {
                drawLine( { first.x + static_cast<f32>( column ), first.y }, { first.x + static_cast<f32>( column ), end.y }, kGridOpacity, 1.0f );
            }

            for ( i32 row{ 1 }; row < mapSize.y && mapSize.y <= kMostGridLines; ++row ) {
                drawLine( { first.x, first.y + static_cast<f32>( row ) }, { end.x, first.y + static_cast<f32>( row ) }, kGridOpacity, 1.0f );
            }

            drawBox( first, end, kBorderOpacity, 1.5f );
        }

        const auto sheet{ isErasing || map.mSource.IsEmpty() ? nullptr : scene::SpriteSheet::Load( map.mSource ) };
        const auto pattern{ sheet ? MakeTilePattern( mEditorState->mTileTool ) : TilePattern{} };
        const bool isStamp{ !pattern.mCells.empty() && mEditorState->mTileTool.mTool == TileTool::eBrush };
        const auto size{ isStamp ? pattern.mSize : core::int2{ 1, 1 } };
        const auto corner{ GetPatternCorner( cell, size ) };

        if ( const auto texture{ !pattern.mCells.empty() ? GetSheetTexture( *sheet ) : renderer::rhi::TextureHandle{} } ) {
            const auto getPoint{ [&]( const float2 &corner ) {
                const auto clip{ getClip( corner ) };
                return ImVec2{ mViewport.mX + ( clip.x / clip.w * 0.5f + 0.5f ) * mViewport.mWidth, mViewport.mY + ( 0.5f - clip.y / clip.w * 0.5f ) * mViewport.mHeight };
            } };
            const auto sampler{ sheet->GetLook() == scene::SpriteLook::ePixels ? imgui::ImageSampler::ePoint : imgui::ImageSampler::eLinear };
            const auto id{ imgui::ImGuiService::Get()->GetTextureID( texture, { .mSampler = sampler } ) };
            const auto tint{ ImGui::GetColorU32( ImVec4{ 1.0f, 1.0f, 1.0f, kGhostOpacity } ) };

            for ( core::int2 place{}; place.y < size.y; ++place.y ) {
                for ( place.x = 0; place.x < size.x; ++place.x ) {
                    const auto &[tile, turn]{ pattern.Get( place ) };
                    const auto *frame{ tile ? sheet->Find( tile->mFrame ) : nullptr };

                    if ( !frame ) {
                        continue;
                    }

                    const float2 low{ corner.x + place.x, corner.y - place.y };
                    const auto high{ low + 1.0f };
                    const auto uv{ GetTurnedUvs( *frame, turn ) };
                    draw->AddImageQuad( id, getPoint( { low.x, high.y } ), getPoint( high ), getPoint( { high.x, low.y } ), getPoint( low ), uv[0], uv[1], uv[2], uv[3], tint );
                }
            }
        }

        drawBox( { corner.x, corner.y + 1 - size.y }, { corner.x + size.x, corner.y + 1 }, 1.0f, 2.0f );
        draw->PopClipRect();
    }

    auto ViewportPanel::UpdateTerrainTool() -> void {
        auto &tool{ mEditorState->mTerrainTool };
        auto &gesture{ mEditorState->mTerrainGesture };
        auto *scene{ mEditorState->mActiveScene };
        auto *current{ mEditorState->GetCurrentTerrain() };

        if ( ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            SetCursorTool( CursorTool::eSelect );
            return;
        }

        if ( !scene || !current || !mEditorState->mActiveCamera || scene->IsPlaying() || scene->IsSimulating() ) {
            ReleaseTerrainStroke();
            gesture.SetTarget( *mEditorState, nullptr );
            return;
        }

        const auto &io{ ImGui::GetIO() };
        gesture.SetTarget( *mEditorState, current );
        const bool released{ !ImGui::IsMouseDown( ImGuiMouseButton_Left ) || io.AppFocusLost };
        const bool navigating{ ImGui::IsMouseDown( ImGuiMouseButton_Right ) || ImGui::IsMouseDown( ImGuiMouseButton_Middle ) || io.KeyAlt };

        if ( released || navigating ) {
            ReleaseTerrainStroke();
        }

        // Ctrl+Z and Ctrl+Shift+Z reach strokes through the editor's undo history.
        if ( io.KeyCtrl && ( ImGui::IsKeyPressed( ImGuiKey_Z ) || ImGui::IsKeyPressed( ImGuiKey_Y ) ) ) {
            ReleaseTerrainStroke();
        }

        mTerrainBrushInputID = ImGui::GetID( "##TerrainBrushInput" );
        const bool ownsInput{ ImGui::GetActiveID() == mTerrainBrushInputID };
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay &&
                              ImGui::IsWindowHovered( ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) &&
                              ( !IsViewportWidgetActive() || ownsInput ) && !ImGui::GetDragDropPayload() &&
                              !navigating && !io.AppFocusLost };

        if ( ( !available && !ownsInput ) || mViewport.mWidth <= 0 || mViewport.mHeight <= 0 ) {
            return;
        }

        // The bracket keys resize the brush, also while it paints.
        if ( available && !io.WantTextInput ) {
            const f32 steps{ ( ImGui::IsKeyPressed( ImGuiKey_RightBracket ) ? 1.0f : 0.0f ) - ( ImGui::IsKeyPressed( ImGuiKey_LeftBracket ) ? 1.0f : 0.0f ) };
            tool.mBrush.mRadius = glm::clamp( tool.mBrush.mRadius * std::pow( kBrushSizeStep, steps ), kSmallestTerrainBrush, kLargestTerrainBrush );
        }

        // Claim the gesture only after toolbar/overlay hit tests. A bare Image
        // leaves LMB to ImGui's window-move ID, which blocked every held frame.
        const auto cursorPosition{ ImGui::GetCursorPos() };
        ImGui::SetCursorScreenPos( { mViewport.mX, mViewport.mY } );
        ImGui::InvisibleButton( "##TerrainBrushInput", { mViewport.mWidth, mViewport.mHeight }, ImGuiButtonFlags_MouseButtonLeft );
        const bool brushActive{ ImGui::IsItemActive() };
        ImGui::SetCursorPos( cursorPosition );
        ImGui::Dummy( { 0, 0 } );

        if ( !available ) {
            return;
        }

        // A stroke stays on the terrain where it began; otherwise the brush is on the one under the mouse.
        const auto hit{ FindTerrainUnderMouse( gesture.IsActive() ? current : nullptr ) };

        if ( !hit ) {
            return;
        }

        if ( brushActive && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            mEditorState->SetCurrentTerrain( *hit->mTerrain );
            gesture.SetTarget( *mEditorState, hit->mTerrain );
            gesture.Begin( *mEditorState, hit->mPosition, io.KeyCtrl );
        }
        else if ( brushActive && !released ) {
            gesture.Update( *mEditorState, hit->mPosition, { io.MouseDelta.x, io.MouseDelta.y }, io.DeltaTime, io.KeyShift );
        }

        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
        DrawTerrainBrush( *hit->mTerrain, hit->mPosition );

        if ( brushActive && !gesture.GetProblem().empty() ) {
            ImGui::SetTooltip( "%s", gesture.GetProblem().c_str() );
        }
    }

    auto ViewportPanel::FindTerrainUnderMouse( const scene::Actor *only ) const -> eastl::optional<TerrainHit> {
        MKT_BEGIN_PROFILER();
        float3 origin{};
        float3 direction{};

        if ( !GetCursorRay( origin, direction ) ) {
            return eastl::nullopt;
        }

        auto &scene{ *mEditorState->mActiveScene };
        eastl::optional<TerrainHit> nearest{};
        f32 nearestDistance{ eastl::numeric_limits<f32>::max() };

        for ( auto [entity, landscape, place, tag]: scene.GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            auto *terrain{ scene.FindByID( tag.GetGuid() ) };
            const auto toWorld{ place.GetWorldTransform() };

            if ( !terrain || ( only && terrain != only ) || !tag.IsActive() || glm::abs( glm::determinant( toWorld ) ) < glm::epsilon<f32>() ) {
                continue;
            }

            const auto toLocal{ glm::inverse( toWorld ) };
            float3 position{};

            if ( !renderer::IntersectTerrain( landscape.GetWorldDescription(), landscape.GetHeightmap(), float3{ toLocal * float4{ origin, 1.0f } },
                     float3{ toLocal * float4{ direction, 0.0f } }, position ) ) {
                continue;
            }

            const auto distance{ glm::distance( origin, float3{ toWorld * float4{ position, 1.0f } } ) };

            if ( distance < nearestDistance ) {
                nearestDistance = distance;
                nearest = TerrainHit{ .mTerrain = terrain, .mPosition = { position.x, position.z } };
            }
        }

        return nearest;
    }

    auto ViewportPanel::DrawTerrainBrush( scene::Actor &terrain, const float2 &position ) -> void {
        const auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };
        const auto &gesture{ mEditorState->mTerrainGesture };
        const auto &tool{ mEditorState->mTerrainTool };
        const auto brush{ tool.GetBrush() };
        const auto heights{ landscape.GetHeightmap() };
        const auto world{ landscape.GetWorldDescription() };
        const auto transform{ mEditorState->mActiveCamera->GetViewProjection() * terrain.GetComponent<scene::TransformComponent>().GetWorldTransform() };

        // A position of the terrain on its ground, in clip space; none past its edge.
        const auto getClip{ [&]( const float2 place ) -> eastl::optional<float4> {
            const auto uv{ ( place - world.mOrigin ) / world.GetWorldSize() };

            if ( glm::any( glm::lessThan( uv, float2{ 0.0f } ) ) || glm::any( glm::greaterThan( uv, float2{ 1.0f } ) ) ) {
                return eastl::nullopt;
            }

            const f32 height{ world.mBaseElevation + ( heights ? heights->Sample( uv ) * world.mHeightScale : 0.0f ) };
            return transform * float4{ place.x, height, place.y, 1.0f };
        } };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        const auto drawLine{ [&]( const float2 from, const float2 to, const f32 opacity ) {
            const auto start{ getClip( from ) };
            const auto end{ getClip( to ) };

            if ( start && end ) {
                DrawClipSpaceLine( *draw, *start, *end, imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline, opacity ), 3.0f );
                DrawClipSpaceLine( *draw, *start, *end, imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, opacity ), 1.4f );
            }
        } };

        // A long line follows the ground in short ones.
        const auto drawLongLine{ [&]( const float2 from, const float2 to, const f32 opacity ) {
            for ( u32 segment{}; segment < kTerrainLineSegments; ++segment ) {
                const f32 share{ 1.0f / static_cast<f32>( kTerrainLineSegments ) };
                drawLine( glm::mix( from, to, static_cast<f32>( segment ) * share ), glm::mix( from, to, static_cast<f32>( segment + 1 ) * share ), opacity );
            }
        } };

        const auto drawRing{ [&]( const float2 centre, const f32 radius, const f32 opacity ) {
            for ( u32 segment{}; segment < kTerrainRingSegments && radius > 0.0f; ++segment ) {
                const f32 step{ glm::two_pi<f32>() / static_cast<f32>( kTerrainRingSegments ) };
                const f32 from{ static_cast<f32>( segment ) * step };
                drawLine( centre + radius * float2{ glm::cos( from ), glm::sin( from ) }, centre + radius * float2{ glm::cos( from + step ), glm::sin( from + step ) }, opacity );
            }
        } };

        if ( tool.GetTool() == renderer::TerrainTool::eRamp ) {
            const auto start{ gesture.IsActive() ? gesture.GetStart() : position };
            const f32 half{ tool.mSettings.mRampWidth * 0.5f };
            drawRing( start, half, 1.0f );
            drawRing( position, half, 1.0f );

            if ( const auto way{ position - start }; glm::length( way ) > 0.0f ) {
                const auto side{ glm::normalize( float2{ -way.y, way.x } ) };

                for ( const f32 sign: { -1.0f, 1.0f } ) {
                    drawLongLine( start + side * half * sign, position + side * half * sign, 1.0f );
                    const f32 outer{ ( half + tool.mSettings.mRampFalloff ) * sign };
                    drawLongLine( start + side * outer, position + side * outer, kHiddenRingOpacity );
                }
            }

            draw->PopClipRect();
            return;
        }

        // A mask stays where it was put while the mouse turns it.
        const bool isPlaced{ gesture.IsActive() && tool.PlacesMask() };
        const auto dab{ isPlaced ? gesture.GetPlacement() : renderer::TerrainDab{ .mTool = tool.GetTool(), .mPosition = position } };

        if ( brush.mShape == renderer::TerrainBrushShape::eAlpha ) {
            const f32 turn{ glm::radians( brush.mRotation + dab.mRotation ) };
            const auto getCorner{ [&]( const u32 corner ) {
                const f32 angle{ turn + glm::quarter_pi<f32>() + glm::half_pi<f32>() * static_cast<f32>( corner ) };
                return dab.mPosition + brush.mRadius * glm::root_two<f32>() * float2{ glm::cos( angle ), glm::sin( angle ) };
            } };

            for ( u32 corner{}; corner < 4; ++corner ) {
                drawLongLine( getCorner( corner ), getCorner( corner + 1 ), 1.0f );
            }
        }
        else {
            drawRing( dab.mPosition, brush.mRadius, 1.0f );
            drawRing( dab.mPosition, brush.mRadius * ( 1.0f - brush.mFalloff ), kHiddenRingOpacity );
        }

        // The mask itself lies on the ground before it's used; a placed one is the ground.
        if ( brush.mShape != renderer::TerrainBrushShape::eCircle && brush.mMask && !gesture.IsActive() ) {
            const f32 reach{ brush.mRadius * ( brush.mShape == renderer::TerrainBrushShape::eAlpha ? glm::root_two<f32>() : 1.0f ) };
            const f32 cell{ 2.0f * reach / static_cast<f32>( kTerrainMaskCells ) };

            for ( u32 index{}; index < kTerrainMaskCells * kTerrainMaskCells; ++index ) {
                const float2 corner{ dab.mPosition - reach + cell * float2{ index % kTerrainMaskCells, index / kTerrainMaskCells } };
                const f32 influence{ renderer::GetTerrainInfluence( corner + cell * 0.5f, dab, brush ) };

                if ( influence <= kFaintestMask ) {
                    continue;
                }

                eastl::array<ImVec2, 4> points{};
                bool isVisible{ true };

                for ( u32 point{}; point < points.size() && isVisible; ++point ) {
                    // Round the quad: ( 0, 0 ), ( 1, 0 ), ( 1, 1 ), ( 0, 1 ).
                    const float2 offset{ point == 1 || point == 2 ? cell : 0.0f, point >= 2 ? cell : 0.0f };
                    const auto clip{ getClip( corner + offset ) };
                    isVisible = clip && clip->w > glm::epsilon<f32>();

                    if ( isVisible ) {
                        points[point] = { mViewport.mX + ( clip->x / clip->w * 0.5f + 0.5f ) * mViewport.mWidth, mViewport.mY + ( 0.5f - clip->y / clip->w * 0.5f ) * mViewport.mHeight };
                    }
                }

                if ( isVisible ) {
                    draw->AddQuadFilled( points[0], points[1], points[2], points[3], imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, influence * kMaskOpacity ) );
                }
            }
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::DrawTerrainToolbar() -> void {
        auto &tool{ mEditorState->mTerrainTool };
        const auto cursor{ ImGui::GetCursorPos() };
        const f32 scale{ ImGui::GetFontSize() / 17.0f };
        const f32 height{ Toolbar::kItemHeight * scale };
        const f32 inset{ Toolbar::kInset * scale };
        const f32 gap{ 4.0f * scale };
        const bool usesBrush{ tool.GetTool() != renderer::TerrainTool::eRamp };
        const bool usesShape{ usesBrush && tool.GetTool() != renderer::TerrainTool::eCopy };
        const bool usesFalloff{ usesShape && tool.mBrush.mShape != renderer::TerrainBrushShape::eAlpha };
        const bool usesStrength{ !tool.PlacesMask() && tool.GetTool() != renderer::TerrainTool::eCopy && tool.GetTool() != renderer::TerrainTool::eVisibility };

        const f32 choiceWidth{ kTerrainChoiceWidth * scale };
        const f32 numberWidth{ kTerrainNumberWidth * scale };
        const u32 choices{ 1u + ( usesShape ? 1u : 0u ) + ( usesFalloff ? 1u : 0u ) };
        const u32 numbers{ ( usesStrength ? 1u : 0u ) + ( usesBrush ? 1u : 0u ) + ( usesFalloff ? 1u : 0u ) };
        const ImVec2 size{ static_cast<f32>( choices ) * choiceWidth + static_cast<f32>( numbers ) * numberWidth + static_cast<f32>( choices + numbers - 1 ) * gap + 2.0f * inset,
            height + 2.0f * inset };

        // Centered below the other toolbars.
        const auto minimum{ DrawToolbarBackground( { mContentViewport.mX + glm::max( ( mContentViewport.mWidth - size.x ) * 0.5f, gap ),
            mContentViewport.mY + mToolbarsBottom }, size, mTerrainToolbarOffset ) };
        ImGui::SetCursorScreenPos( { minimum.x + inset, minimum.y + inset } );
        ImGui::BeginGroup();

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 6.0f * scale, ( height - ImGui::GetFontSize() ) * 0.5f } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ gap, gap } };
        const imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f * scale, 8.0f * scale } };
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, Toolbar::kRounding * scale };

        // Draws a combo of options and returns the one that was picked.
        const auto drawChoice{ [&]( const core::cstr id, const core::cstr tooltipKey, const TerrainOption &current, const u32 count, const auto &getOption ) -> eastl::optional<u32> {
            eastl::optional<u32> picked{};
            const auto getLabel{ []( const TerrainOption &option ) { return string::Format( "{}  {}", option.mIcon, MKT_LOC( option.mLabelKey ) ); } };
            ImGui::SetNextItemWidth( choiceWidth );

            if ( ImGui::BeginCombo( id, getLabel( current ).c_str() ) ) {
                mPickingBlockedByOverlay = true;

                for ( u32 index{}; index < count; ++index ) {
                    const auto option{ getOption( index ) };

                    if ( ImGui::Selectable( getLabel( option ).c_str(), option.mLabelKey == current.mLabelKey ) ) {
                        picked = index;
                    }
                }

                ImGui::EndCombo();
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( tooltipKey ).c_str() );
            mPickingBlockedByOverlay |= ImGui::IsItemActive();
            return picked;
        } };

        const auto drawNumber{ [&]( const core::cstr id, const core::cstr tooltipKey, f32 &value, const float2 range, const core::cstr format, const ImGuiSliderFlags flags ) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth( numberWidth );
            ImGui::SliderFloat( id, &value, range.x, range.y, format, ImGuiSliderFlags_AlwaysClamp | flags );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( tooltipKey ).c_str() );
            mPickingBlockedByOverlay |= ImGui::IsItemActive();
        } };

        if ( const auto picked{ drawChoice( "##TerrainTool", "terrain_toolbar_tool", GetTerrainToolOption( tool.GetTool() ), static_cast<u32>( renderer::TerrainTool::eCount ),
                 []( const u32 index ) { return GetTerrainToolOption( static_cast<renderer::TerrainTool>( index ) ); } ) } ) {
            const auto next{ static_cast<renderer::TerrainTool>( *picked ) };
            ReleaseTerrainStroke();
            tool.mMode = next == renderer::TerrainTool::ePaint ? TerrainEditMode::ePaint : TerrainEditMode::eSculpt;
            tool.mSculptTool = next == renderer::TerrainTool::ePaint ? tool.mSculptTool : next;
        }

        if ( usesShape ) {
            ImGui::SameLine();

            if ( const auto picked{ drawChoice( "##TerrainShape", "terrain_toolbar_brush", GetTerrainShapeOption( tool.mBrush.mShape ), static_cast<u32>( renderer::TerrainBrushShape::eCount ),
                     []( const u32 index ) { return GetTerrainShapeOption( static_cast<renderer::TerrainBrushShape>( index ) ); } ) } ) {
                tool.mBrush.mShape = static_cast<renderer::TerrainBrushShape>( *picked );
            }
        }

        if ( usesFalloff ) {
            ImGui::SameLine();

            if ( const auto picked{ drawChoice( "##TerrainFalloff", "terrain_toolbar_falloff", GetTerrainFalloffOption( tool.mBrush.mFalloffShape ), static_cast<u32>( renderer::TerrainFalloff::eCount ),
                     []( const u32 index ) { return GetTerrainFalloffOption( static_cast<renderer::TerrainFalloff>( index ) ); } ) } ) {
                tool.mBrush.mFalloffShape = static_cast<renderer::TerrainFalloff>( *picked );
            }
        }

        if ( usesStrength ) {
            drawNumber( "##TerrainStrength", "terrain_brush_strength", tool.mBrush.mStrength, { 0.0f, 1.0f }, ICON_FA_GAUGE_HIGH "  %.2f", ImGuiSliderFlags_None );
        }

        if ( usesBrush ) {
            drawNumber( "##TerrainSize", "terrain_brush_radius_help", tool.mBrush.mRadius, { kSmallestTerrainBrush, kLargestTerrainBrush }, ICON_FA_CIRCLE "  %.1f m", ImGuiSliderFlags_Logarithmic );
        }

        if ( usesFalloff ) {
            drawNumber( "##TerrainFalloffWidth", "terrain_brush_falloff", tool.mBrush.mFalloff, { 0.0f, 1.0f }, ICON_FA_CIRCLE_NOTCH "  %.2f", ImGuiSliderFlags_None );
        }

        ImGui::EndGroup();
        const ImRect content{ ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };

        // The lists and sliders are not for dragging, but a drag that began beside them goes on over them.
        if ( !content.Contains( ImGui::GetMousePos() ) || ImGui::GetActiveID() == ImGui::GetID( "##TerrainToolbarDrag" ) ) {
            DragToolbar( "##TerrainToolbarDrag", minimum, size, mTerrainToolbarOffset );
        }

        ImGui::SetCursorPos( cursor );
    }

    auto ViewportPanel::ReleaseSoftBodyGrab() -> void {
        if ( !mSoftBodyDrag.mScene ) {
            return;
        }

        if ( auto *world{ mSoftBodyDrag.mScene->GetPhysics() } ) {
            world->EndSoftBodyGrab();
        }

        mSoftBodyDrag = {};
    }

    auto ViewportPanel::UpdateSoftBodyTool() -> void {
        auto *scene{ mEditorState->mActiveScene };
        const auto *camera{ mEditorState->mActiveCamera };

        if ( !scene || !scene->GetPhysics() || !camera || mViewport.mWidth <= 0.0f || mViewport.mHeight <= 0.0f ) {
            ReleaseSoftBodyGrab();
            return;
        }

        auto &world{ *scene->GetPhysics() };
        const bool simulating{ scene->IsPlaying() || scene->IsSimulating() };
        const bool cancel{ ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed( ImGuiKey_Escape ) ||
                           ImGui::IsMouseDown( ImGuiMouseButton_Right ) || ImGui::IsMouseDown( ImGuiMouseButton_Middle ) };

        if ( mSoftBodyDrag.mScene &&
             ( mSoftBodyDrag.mScene != scene || !simulating || cancel || !world.IsSoftBodyGrabActive() ||
                 !ImGui::IsMouseDown( ImGuiMouseButton_Left ) || !ImGui::IsMousePosValid() ) ) {
            ReleaseSoftBodyGrab();
        }

        const auto mouse{ ImGui::GetMousePos() };
        const auto viewProjection{ camera->GetViewProjection() };
        const core::float4 image{ mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
        const core::float2 cursor{ mouse.x, mViewport.mY + mViewport.mHeight - ( mouse.y - mViewport.mY ) };
        const auto unproject = [&]( core::f32 depth ) {
            return glm::unProjectZO( core::float3{ cursor, depth }, camera->GetViewMatrix(), camera->GetProjection(), image );
        };

        physics::SoftBodyHit hit{};
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay && ImGui::IsWindowHovered() &&
                              !IsViewportWidgetActive() && !ImGui::GetIO().KeyAlt && !ImGui::GetDragDropPayload() && !cancel };

        if ( !mSoftBodyDrag.mScene && available ) {
            const auto nearPoint{ unproject( 0.0f ) };
            const auto farPoint{ unproject( 1.0f ) };
            hit = world.PickSoftBody( physics::RayCast{ nearPoint, farPoint - nearPoint } );

            if ( hit.mEntity != entt::null && simulating ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );

                if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && world.BeginSoftBodyGrab( hit ) ) {
                    const auto clip{ viewProjection * core::float4{ hit.mPosition, 1.0f } };
                    const auto depth{ clip.z / clip.w };

                    // Keep the particle offset from the cursor to avoid a jump on the first frame.
                    mSoftBodyDrag = {
                        .mScene = scene::WorldHandle{ scene },
                        .mEntity = hit.mEntity,
                        .mParticle = hit.mParticle,
                        .mDepth = depth,
                        .mOffset = hit.mPosition - unproject( depth )
                    };
                }
            }
        }

        if ( mSoftBodyDrag.mScene ) {
            world.SetSoftBodyGrabTarget( unproject( mSoftBodyDrag.mDepth ) + mSoftBodyDrag.mOffset );
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
        }

        DrawSoftBodyVertices( hit.mEntity, hit.mParticle );
    }

    auto ViewportPanel::DrawSoftBodyVertices( entt::entity hovered, core::u32 hoveredParticle ) -> void {
        using Visibility = EditorState::ViewSettings::SoftBodyVertexVisibility;
        const auto visibility{ mEditorState->mViewSettings.mSoftBodyVertexVisibility };
        auto *scene{ mEditorState->mActiveScene };
        const auto *camera{ mEditorState->mActiveCamera };

        if ( visibility == Visibility::eHidden || !scene || !scene->GetPhysics() || !camera ||
             mViewport.mWidth <= 0.0f || mViewport.mHeight <= 0.0f ) {
            return;
        }

        auto &world{ *scene->GetPhysics() };
        const auto viewProjection{ camera->GetViewProjection() };
        const core::float4 image{ mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
        const auto particleColor{ imgui::GetColorU32( imgui::ThemeColor::eOverlayText ) };
        const auto pinnedColor{ imgui::GetColorU32( imgui::ThemeColor::eInfo ) };
        const auto activeColor{ imgui::GetColorU32( imgui::ThemeColor::eGizmoActive ) };
        const auto markerOutline{ imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline ) };
        eastl::vector<physics::SoftBodyParticle> particles{};
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { image.x, image.y }, { image.x + image.z, image.y + image.w }, true );

        const auto drawEntity = [&]( entt::entity entity ) -> void {
            world.ReadSoftBodyParticles( entity, particles );

            for ( core::usize index{}; index < particles.size(); ++index ) {
                const auto &particle{ particles[index] };
                const auto clip{ viewProjection * core::float4{ particle.mPosition, 1.0f } };

                if ( clip.w <= 0.0f || clip.z < 0.0f || clip.z > clip.w || glm::abs( clip.x ) > clip.w || glm::abs( clip.y ) > clip.w ) {
                    continue;
                }

                const auto ndc{ core::float2{ clip } / clip.w };
                const ImVec2 position{ image.x + ( ndc.x * 0.5f + 0.5f ) * image.z, image.y + ( 0.5f - ndc.y * 0.5f ) * image.w };
                const bool active{ ( mSoftBodyDrag.mScene && entity == mSoftBodyDrag.mEntity && index == mSoftBodyDrag.mParticle ) ||
                                   ( entity == hovered && index == hoveredParticle ) };
                const auto radius{ active ? 5.0f : particle.mPinned ? 3.5f
                                                                    : 2.5f };
                const auto color{ active ? activeColor : particle.mPinned ? pinnedColor
                                                                          : particleColor };
                draw->AddCircleFilled( position, radius + 1.0f, markerOutline );
                draw->AddCircleFilled( position, radius, color );
            }
        };

        if ( visibility == Visibility::eAll ) {
            for ( const auto entity: scene->GetRegistry().view<scene::ClothComponent>() ) {
                drawEntity( entity );
            }

            for ( const auto entity: scene->GetRegistry().view<scene::SoftBodyComponent>() ) {
                if ( !scene->GetRegistry().all_of<scene::ClothComponent>( entity ) ) {
                    drawEntity( entity );
                }
            }
        }
        else if ( mSoftBodyDrag.mScene ) {
            drawEntity( mSoftBodyDrag.mEntity );
        }
        else if ( const auto *selected{ scene->FindByID( mEditorState->mSelectedEntityID ) } ) {
            drawEntity( selected->Get() );
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::UpdatePicking() -> void {
        const auto mouse{ ImGui::GetMousePos() };
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay &&
                              ImGui::IsWindowHovered() && !IsViewportWidgetActive() &&
                              !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() && !ImGui::GetIO().KeyAlt &&
                              !ImGui::IsMouseDown( ImGuiMouseButton_Right ) && !ImGui::IsMouseDown( ImGuiMouseButton_Middle ) &&
                              !ImGui::GetDragDropPayload() && mEditorState->mEditorRenderer && mEditorState->mActiveScene };
        if ( available && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            // A new gesture supersedes any readback still pending for the previous one.
            CancelPicking();
            mBoxStart = mBoxEnd = mouse;
            mBoxActive = true;
            mBoxDragged = false;
            mBoxScene = mEditorState->mActiveScene;
            mBoxAppend = ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl;
            mPickParent = ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left );
        }
        if ( mBoxActive ) {
            mBoxEnd = { glm::clamp( mouse.x, mViewport.mX, mViewport.mX + mViewport.mWidth - 0.01f ),
                glm::clamp( mouse.y, mViewport.mY, mViewport.mY + mViewport.mHeight - 0.01f ) };
            mBoxDragged |= ImGui::IsMouseDragging( ImGuiMouseButton_Left );
            if ( ImGui::GetIO().AppFocusLost || mBoxScene != mEditorState->mActiveScene ||
                 ImGui::IsKeyPressed( ImGuiKey_Escape ) || ImGui::IsMouseDown( ImGuiMouseButton_Right ) ) {
                CancelPicking();
            }
            else if ( ImGui::IsMouseReleased( ImGuiMouseButton_Left ) ) {
                mBoxActive = false;
                const renderer::ReadPixelViewportInfo info{ mBoxEnd.x, mBoxEnd.y,
                    mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };

                if ( mBoxDragged || mBoxAppend ? GetPicking( *mEditorState->mEditorRenderer ).RequestPick( info ) : RequestStackedPick( info ) ) {
                    mPickRectangle = mBoxDragged;
                    mPickAppend = mBoxAppend;
                    mPendingRectangleFirst = { mBoxStart.x, mBoxStart.y,
                        mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
                    mPendingRectangleLast = info;
                    mPickForTexture = mPickForContext = false;
                    mPickScene = mEditorState->mActiveScene;
                    mPickRevision = mEditorState->GetRevision();
                }
            }
        }

        // Exponential fade is independent of refresh rate; clip to the scene image.
        const float goal{ mBoxActive && mBoxDragged ? 1.0f : 0.0f };
        mBoxOpacity += ( goal - mBoxOpacity ) * ( 1.0f - std::exp( -18.0f * ImGui::GetIO().DeltaTime ) );
        if ( mBoxOpacity > 0.005f ) {
            auto *draw{ ImGui::GetWindowDrawList() };
            // On whole pixels, so that the line is sharp.
            const ImVec2 minimum{ glm::floor( glm::min( mBoxStart.x, mBoxEnd.x ) ), glm::floor( glm::min( mBoxStart.y, mBoxEnd.y ) ) };
            const ImVec2 maximum{ glm::floor( glm::max( mBoxStart.x, mBoxEnd.x ) ), glm::floor( glm::max( mBoxStart.y, mBoxEnd.y ) ) };
            draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );
            draw->AddRectFilled( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eAccent, kBoxFillOpacity * mBoxOpacity ) );
            draw->AddRect( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eAccent, mBoxOpacity ) );
            draw->PopClipRect();
        }
    }

    auto ViewportPanel::UpdateAnimationDrop() -> void {
        const auto *payload{ ImGui::GetDragDropPayload() };
        if ( mAnimationDropWorld && ( mAnimationDropWorld.GetPtr() != mEditorState->mActiveScene ||
             mEditorState->mRuntimeActive || mPickRevision != mEditorState->GetRevision() ||
             ImGui::IsKeyPressed( ImGuiKey_Escape ) || ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ||
             ( payload && !payload->IsDataType( kAnimationDragPayload ) ) ) ) {
            CancelPicking();
        }
        if ( !mEditorState->HasWorkspace() || mEditorState->mRuntimeActive || !mEditorState->mEditorRenderer ) {
            return;
        }
        const ImRect image{
            { mViewport.mX, mViewport.mY },
            { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight },
        };
        if ( !mPickingBlockedByOverlay && ImGui::BeginDragDropTargetCustom( image, ImGui::GetID( "ViewportAnimationTarget" ) ) ) {
            if ( const auto *drop{ ImGui::AcceptDragDropPayload( kAnimationDragPayload ) };
                 drop && drop->Data && drop->DataSize > 1 &&
                 static_cast<const char *>( drop->Data )[drop->DataSize - 1] == 0 ) {
                CancelPicking();
                mAnimationDropPath = filesystem::Path{ static_cast<const char *>( drop->Data ) };
                mAnimationDropWorld = scene::WorldHandle{ mEditorState->mActiveScene };
                const auto mouse{ ImGui::GetMousePos() };
                mAnimationDropViewport = renderer::ReadPixelViewportInfo{
                    .mX = mouse.x,
                    .mY = mouse.y,
                    .mViewportX = mViewport.mX,
                    .mViewportY = mViewport.mY,
                    .mViewportWidth = mViewport.mWidth,
                    .mViewportHeight = mViewport.mHeight,
                };
                mPickRevision = mEditorState->GetRevision();
            }
            ImGui::EndDragDropTarget();
        }
        // Freeze the release position and use the normal asynchronous GPU pick.
        // Retry a busy readback slot without a CPU wait or changing selection.
        if ( mAnimationDropWorld && !mPickForAnimation &&
             GetPicking( *mEditorState->mEditorRenderer ).RequestPick( mAnimationDropViewport ) ) {
            mPickForAnimation = true;
            mPickScene = mAnimationDropWorld.GetPtr();
        }
    }

    auto ViewportPanel::UpdateTextureDrop() -> void {
        if ( !mEditorState->HasWorkspace() || mEditorState->mRuntimeActive || !mEditorState->mEditorRenderer ) {
            return;
        }
        // Use ImGui's preview/delivery phases: preview queries the ID buffer,
        // delivery freezes a fresh query at the release position before opening UI.
        // https://github.com/ocornut/imgui/blob/master/imgui_demo.cpp
        const ImRect image{ { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight } };
        if ( ImGui::BeginDragDropTargetCustom( image, ImGui::GetID( "ViewportTextureTarget" ) ) ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE",
                     ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) } ) {
                if ( payload->Data && payload->DataSize > 1 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == 0 ) {
                    mTextureDropPath = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                    mTextureDropScene = mEditorState->mActiveScene;

                    if ( payload->IsDelivery() || !mTexturePickPending ) {
                        const auto mouse{ ImGui::GetMousePos() };
                        const renderer::ReadPixelViewportInfo info{ mouse.x, mouse.y, mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
                        if ( payload->IsDelivery() ) {
                            GetPicking( *mEditorState->mEditorRenderer ).CancelPick();
                        }

                        if ( GetPicking( *mEditorState->mEditorRenderer ).RequestPick( info ) ) {
                            mTexturePickPending = mPickForTexture = true;
                            mTextureDelivered = payload->IsDelivery();
                            mPickRectangle = mPickForContext = mPickForMaterial = false;
                            mPickScene = mEditorState->mActiveScene;
                            mPickRevision = mEditorState->GetRevision();
                        }
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }

        if ( !ImGui::GetDragDropPayload() ) {
            SetHoverHighlight( *mEditorState->mEditorRenderer, 0 );
        }

        if ( mOpenTexturePopup ) {
            mOpenTexturePopup = false;
            const auto metadata{ asset::AssetRegistryService::Get()->FindMetadata( asset::AssetRef<asset::Texture>{ mTextureDropPath }.GetID() ) };
            mTextureImported = metadata && metadata->IsPersistent();
            mTextureUsage = mTextureTargetID ? 0 : 1;
            mTextureMap = 0;
            mTextureUnique = true;
            mTextureUv = { 1, 1, 0, 0 };
            mTextureError.clear();
            mTextureRequest = {};
            ImGui::OpenPopup( "Apply texture to scene" );
        }

        // The viewport has no window padding; give this modal its own inset and
        // a bounded width so long paths scroll inside their field.
        const float scale{ ImGui::GetFontSize() / 17.0f };
        const float popupWidth{ ImGui::GetFontSize() * 34.0f };
        const imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 14.0f * scale, 14.0f * scale } };
        const imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 10.0f * scale, 8.0f * scale } };
        const imgui::ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ 6.0f * scale, 4.0f * scale } };
        ImGui::SetNextWindowSizeConstraints( { popupWidth, 0.0f }, { popupWidth, FLT_MAX } );

        if ( imgui::widget::BeginDialog( "Apply texture to scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::TextDisabled( mTextureImported ? "Registered texture: choose application properties." : "New texture: import and apply using the project's texture policy." );
            ImGui::PopTextWrapPos();
            ImGui::Spacing();

            // Keep every property label on the left and stretch its control to
            // the same right edge, matching the inspector's material rows.
            ImGui::BeginDisabled( mTextureRequest.GetState() != asset::AssetState::eUnloaded );
            if ( ImGui::BeginTable( "##TextureDropProperties", 2,
                     ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) ) {
                ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize( "Material map" ).x );
                ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );

                BeginDropPropertyRow( "Path" );
                eastl::string texturePath{ mTextureDropPath.GetC_Str() };
                ImGui::InputText( "##TextureDropPath", texturePath.data(), texturePath.size() + 1,
                    ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );

                BeginDropPropertyRow( "Apply as" );
                ImGui::Combo( "##TextureDropUsage", &mTextureUsage, "Mesh texture\0Equirectangular environment cubemap\0" );

                if ( mTextureUsage == 0 ) {
                    static constexpr const char *maps{ "Base color\0Normal\0Metallic / roughness\0Occlusion\0Emission\0Height\0" };
                    BeginDropPropertyRow( "Material map" );
                    ImGui::Combo( "##TextureDropMap", &mTextureMap, maps );

                    BeginDropPropertyRow( "UV tiling" );
                    ImGui::DragFloat2( "##TextureDropUvTiling", &mTextureUv.x, 0.01f );

                    BeginDropPropertyRow( "UV offset" );
                    ImGui::DragFloat2( "##TextureDropUvOffset", &mTextureUv.z, 0.01f );
                }

                ImGui::EndTable();
            }

            if ( mTextureUsage == 0 ) {
                DrawInlineSwitch( "Make material unique for this mesh", mTextureUnique );
                if ( !mTextureTargetID ) {
                    ImGui::TextDisabled( "Drop onto a mesh to assign a material texture." );
                }
            }
            else {
                ImGui::TextWrapped( "Use a flat 2:1 equirectangular panorama. Mikoto projects it into its environment cubemap; existing cube/array textures are not accepted here." );
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            const ImVec2 buttonSize{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f,
                ImGui::GetFrameHeight() + 6.0f * scale };
            const bool applicable{ mTextureDropScene == mEditorState->mActiveScene && ( mTextureUsage == 1 || mTextureTargetID != 0 ) };
            ImGui::BeginDisabled( !applicable );

            if ( ImGui::Button( mTextureImported ? "Apply" : "Import and apply", buttonSize ) ) {
                mTextureError.clear();
                mTextureRequest = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ mTextureDropPath },
                    asset::TextureLoadDescription{ .mPath = mTextureDropPath, .mDimension = renderer::rhi::TextureDimension::eTexture2D } );
            }

            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( ImGui::Button( "Cancel", buttonSize ) ) {
                mTextureRequest = {};
                ImGui::CloseCurrentPopup();
            }

            if ( mTextureRequest.GetState() == asset::AssetState::eFailed ) {
                mTextureError = mTextureRequest.GetError();
                mTextureRequest = {};
            }

            if ( const auto texture{ mTextureRequest.GetIfReady() } ) {
                auto *scene{ mEditorState->mActiveScene };
                auto *target{ scene ? scene->FindByID( mTextureTargetID ) : nullptr };
                if ( mTextureDropScene != scene || !scene ) {
                    mTextureError = "The target scene changed.";
                }
                else if ( texture->GetResource()->GetDimension() != renderer::rhi::TextureDimension::eTexture2D ) {
                    mTextureError = "Only flat 2D textures and equirectangular panoramas are supported.";
                }
                else if ( mTextureUsage == 1 && texture->GetWidth() != texture->GetHeight() * 2 ) {
                    mTextureError = "An equirectangular environment must have a 2:1 width/height ratio.";
                }
                else if ( mTextureUsage == 1 ) {
                    auto material{ core::Ref<material::SkyboxMaterial>::New( "Dropped environment" ) };
                    material->SetEquirectangular( mTextureRequest );
                    SetSkyPicture( *mEditorState, material );
                    ImGui::CloseCurrentPopup();
                }
                else if ( target && target->HasComponent<scene::MaterialComponent>() ) {
                    auto &component{ target->GetComponent<scene::MaterialComponent>() };
                    auto *surface{ dynamic_cast<material::SurfaceMaterial *>( component.GetMaterial().GetPtr() ) };

                    if ( surface ) {
                        const core::u64 targetID{ target->GetComponent<scene::TagComponent>().GetGuid() };
                        const auto label{ MKT_LOC( "undo_apply_texture" ) };
                        const ScopedUndoTransaction transaction{ mEditorState->mUndo, *mEditorState, label };
                        const ScopedActorEdit edit{ *mEditorState, label, eastl::span<const core::u64>{ &targetID, 1 } };
                        auto material{ mTextureUnique ? material::SurfaceMaterialHandle::New( *surface ) : core::Ref<material::SurfaceMaterial>{ surface } };

                        // A shared material changes in place, outside the actor: record the material itself.
                        const auto materialBefore{ mTextureUnique ? eastl::string{} : material->CaptureSnapshot() };

                        constexpr material::MapType types[]{ material::MapType::eBaseColor, material::MapType::eNormal,
                            material::MapType::eMetalnessRoughness, material::MapType::eOcclusion, material::MapType::eEmission, material::MapType::eHeight };
                        material->SetTexture( types[mTextureMap], mTextureRequest );
                        material->SetUvTransform( mTextureUv );
                        component.SetMaterial( material );
                        if ( mTextureUnique ) {
                            component.SetIsInternal( false );
                        }
                        else if ( auto materialAfter{ material->CaptureSnapshot() }; materialAfter != materialBefore ) {
                            const auto memory{ materialBefore.size() + materialAfter.size() };

                            mEditorState->mUndo.Push( *mEditorState, label,
                                eastl::make_unique<UndoSnapshotCommand<eastl::string>>(
                                    UndoDocument{ .mKind = UndoDocumentKind::eAsset, .mName = material->GetName() },
                                    materialBefore, eastl::move( materialAfter ),
                                    [material]( EditorState &, const eastl::string &snapshot ) {
                                        // A captured handle is const; a copy reaches the shared material itself.
                                        auto target{ material };
                                        target->RestoreSnapshot( snapshot );
                                    },
                                    memory ) );
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    else {
                        mTextureError = "The mesh needs a surface material.";
                    }
                }
                else {
                    mTextureError = "The target mesh no longer exists.";
                }

                mTextureRequest = {};
            }

            if ( !mTextureError.empty() ) {
                ImGui::TextWrapped( "%s", mTextureError.c_str() );
            }

            imgui::widget::EndDialog();
        }
    }

    auto ViewportPanel::UpdateMaterialDrop() -> void {
        if ( !mEditorState->HasWorkspace() || mEditorState->mRuntimeActive || !mEditorState->mEditorRenderer ) {
            return;
        }

        if ( mMaterialDropScene && mMaterialDropScene != mEditorState->mActiveScene ) {
            CancelPicking();
            mMaterialDropScene = nullptr;
            mMaterialRequest = {};
            mMaterialTargetID = 0;
        }

        // Resolve the asset during preview so only surface materials query a mesh.
        // Follow the texture drop's ImGui preview/delivery flow and asynchronous ID picking.
        // https://github.com/ocornut/imgui/blob/master/imgui_demo.cpp
        bool hovering{};
        const ImRect image{ { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight } };
        if ( ImGui::BeginDragDropTargetCustom( image, ImGui::GetID( "ViewportMaterialTarget" ) ) ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL",
                     ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) } ) {
                if ( payload->Data && payload->DataSize > 1 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == 0 ) {
                    const filesystem::Path path{ static_cast<const char *>( payload->Data ) };
                    hovering = true;

                    if ( path != mMaterialDropPath || mMaterialDropScene != mEditorState->mActiveScene || !mMaterialRequest ) {
                        CancelPicking();
                        mMaterialDropPath = path;
                        mMaterialDropScene = mEditorState->mActiveScene;
                        mMaterialTargetID = 0;
                        mMaterialUnique = false;
                        mMaterialRequest = asset::AssetRegistryService::Get()->Load<asset::Material>( asset::AssetRef<asset::Material>{ path },
                            asset::MaterialLoadDescription{ .mPath = path } );
                    }

                    const auto mouse{ ImGui::GetMousePos() };
                    if ( !mMaterialDelivered ) {
                        mMaterialDropViewport = { mouse.x, mouse.y, mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight };
                    }

                    if ( payload->IsDelivery() ) {
                        GetPicking( *mEditorState->mEditorRenderer ).CancelPick();
                        mMaterialPickPending = mPickForMaterial = false;
                        mMaterialDelivered = true;
                    }
                }
            }

            ImGui::EndDragDropTarget();
        }

        const auto loaded{ mMaterialRequest.GetIfReady() };
        auto resource{ loaded ? loaded->GetResource() : material::MaterialHandle{} };
        auto *surface{ dynamic_cast<material::SurfaceMaterial *>( resource.GetPtr() ) };
        auto *skybox{ dynamic_cast<material::SkyboxMaterial *>( resource.GetPtr() ) };

        if ( hovering || mMaterialDelivered ) {
            if ( surface && !mMaterialPickPending ) {
                if ( GetPicking( *mEditorState->mEditorRenderer ).RequestPick( mMaterialDropViewport ) ) {
                    mMaterialPickPending = mPickForMaterial = true;
                    mPickForTexture = mPickRectangle = mPickForContext = false;
                    mPickScene = mMaterialDropScene;
                    mPickRevision = mEditorState->GetRevision();
                }
            }
            else if ( !surface ) {
                SetHoverHighlight( *mEditorState->mEditorRenderer, 0 );
                if ( mMaterialDelivered && ( resource || mMaterialRequest.GetState() == asset::AssetState::eFailed ) ) {
                    mMaterialDelivered = false;
                    mOpenMaterialPopup = true;
                }
            }
        }

        if ( mOpenMaterialPopup ) {
            mOpenMaterialPopup = false;
            ImGui::OpenPopup( "Apply material to scene" );
        }

        const float scale{ ImGui::GetFontSize() / 17.0f };
        const float width{ ImGui::GetFontSize() * 34.0f };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ 14.0f * scale, 14.0f * scale } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 10.0f * scale, 8.0f * scale } };
        ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, FLT_MAX } );

        if ( imgui::widget::BeginDialog( "Apply material to scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            auto *scene{ mEditorState->mActiveScene };
            auto *target{ scene && scene == mMaterialDropScene ? scene->FindByID( mMaterialTargetID ) : nullptr };
            const bool mesh{ target && target->HasComponent<scene::MeshComponent>() && target->GetComponent<scene::MeshComponent>().HasMesh() };

            if ( ImGui::BeginTable( "MaterialDropProperties", 2, ImGuiTableFlags_SizingStretchProp ) ) {
                ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed, 112.0f * scale );
                ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );
                BeginDropPropertyRow( "Path" );
                eastl::string path{ mMaterialDropPath.GetC_Str() };
                ImGui::InputText( "##MaterialDropPath", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );
                BeginDropPropertyRow( "Material" );
                ImGui::TextUnformatted( resource ? resource->GetName().c_str() : "Unavailable" );
                BeginDropPropertyRow( "Apply to" );
                ImGui::TextUnformatted( skybox ? "Scene environment" : mesh ? target->GetComponent<scene::TagComponent>().GetTag().c_str()
                                                                            : "No mesh under cursor" );
                ImGui::EndTable();
            }

            if ( surface ) {
                DrawInlineSwitch( "Create a unique copy for this mesh", mMaterialUnique );
                ImGui::TextWrapped( "Replace this mesh's entire surface material. A unique copy can be edited independently of the source asset." );
            }
            else if ( skybox ) {
                ImGui::TextWrapped( "Replace the scene's skybox and environment lighting with this material." );
            }
            else {
                ImGui::TextWrapped( "%s", mMaterialRequest.GetState() == asset::AssetState::eFailed
                                              ? mMaterialRequest.GetError().c_str()
                                              : "Drop a surface or skybox material here." );
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            const ImVec2 size{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f, ImGui::GetFrameHeight() + 6.0f * scale };
            ImGui::BeginDisabled( !scene || scene != mMaterialDropScene || ( !skybox && !( surface && mesh ) ) );
            if ( ImGui::Button( "Apply", size ) ) {
                if ( surface ) {
                    const core::u64 targetID{ target->GetComponent<scene::TagComponent>().GetGuid() };
                    const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_apply_material" ), eastl::span<const core::u64>{ &targetID, 1 } };

                    if ( !target->HasComponent<scene::MaterialComponent>() ) {
                        target->AddComponent<scene::MaterialComponent>();
                    }
                    auto &component{ target->GetComponent<scene::MaterialComponent>() };
                    component.SetMaterial( mMaterialUnique ? material::SurfaceMaterialHandle::New( *surface ) : core::Ref<material::SurfaceMaterial>{ surface } );
                    component.SetIsInternal( false );
                }
                else {
                    SetSkyPicture( *mEditorState, resource );
                }

                ImGui::CloseCurrentPopup();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( ImGui::Button( "Cancel", size ) ) {
                ImGui::CloseCurrentPopup();
            }

            imgui::widget::EndDialog();
        }
    }

    // Nearer or farther than this, a small move of the mouse would hardly move the view, or throw it away.
    static constexpr core::f32 kNearestPan{ 0.1f };
    static constexpr core::f32 kFarthestPan{ 500.0f };

    auto ViewportPanel::FindPanDepth() const -> core::f32 {
        const auto &camera{ *mEditorState->mEditorCamera };
        const auto mouse{ ImGui::GetMousePos() };
        const core::float3 place{ FindPlaceAt( { mouse.x, mouse.y } ) - mEditorState->mActiveScene->GetOrigin() };

        return glm::clamp( glm::dot( place - camera.GetPosition(), camera.GetTargetForward() ), kNearestPan, kFarthestPan );
    }

    auto ViewportPanel::UpdatePan() -> void {
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay && ImGui::IsWindowHovered() && !IsViewportWidgetActive() &&
                              !ImGui::GetDragDropPayload() && mEditorState->mActiveScene && !IsCameraNavigating() };

        if ( available && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            mPanDepth = FindPanDepth();
        }

        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) || ImGui::GetIO().AppFocusLost ) {
            mPanDepth.reset();
        }

        if ( available || mPanDepth ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
        }

        if ( !mPanDepth || mViewport.mHeight <= 0.0f ) {
            return;
        }

        // The projection's second row scales heights to -1..1: at the depth itself, or in perspective at a depth of one.
        auto &camera{ *mEditorState->mEditorCamera };
        const auto depth{ camera.IsOrthographic() ? 1.0f : *mPanDepth };
        const auto unitsPerPixel{ 2.0f * depth / ( glm::abs( camera.GetProjection()[1][1] ) * mViewport.mHeight ) };
        const auto &moved{ ImGui::GetIO().MouseDelta };

        camera.TranslateView( ( camera.GetScreenUp() * moved.y - camera.GetScreenRight() * moved.x ) * unitsPerPixel );
    }

    auto ViewportPanel::UpdateCameraWheel() -> void {
        constexpr f32 kSpeedPerStep{ 1.15f };
        constexpr f32 kShownSeconds{ 1.5f };
        constexpr f32 kFadeSeconds{ 0.3f };

        auto &camera{ *mEditorState->mEditorCamera };
        const auto &io{ ImGui::GetIO() };

        if ( io.MouseWheel != 0.0f ) {
            if ( IsCameraNavigating() && !camera.IsPlanar() ) {
                camera.SetMovementSpeed( camera.GetMovementSpeed() * glm::pow( kSpeedPerStep, io.MouseWheel ) );
                mShowsOrbitDistance = false;
                mCameraMeterSeconds = kShownSeconds;
            }
            else if ( mSceneImageHovered && !mPickingBlockedByOverlay && ImGui::IsWindowHovered() && !IsViewportWidgetActive() ) {
                const auto heightBefore{ camera.GetOrthographicHeight() };
                camera.Dolly( io.MouseWheel );

                // What is under the mouse stays there.
                if ( camera.IsOrthographic() ) {
                    const auto change{ ( heightBefore - camera.GetOrthographicHeight() ) / mViewport.mHeight };
                    const auto right{ io.MousePos.x - ( mViewport.mX + mViewport.mWidth * 0.5f ) };
                    const auto up{ mViewport.mY + mViewport.mHeight * 0.5f - io.MousePos.y };
                    camera.TranslateView( ( camera.GetScreenRight() * right + camera.GetScreenUp() * up ) * change );
                    mCameraMeterSeconds = 0.0f;
                    return;
                }

                // Flying, there is no point to be near to or far from.
                if ( camera.GetNavigationMode() == scene::CameraNavigationMode::eOrbit ) {
                    mShowsOrbitDistance = true;
                    mCameraMeterSeconds = kShownSeconds;
                }
            }
        }

        if ( mCameraMeterSeconds > 0.0f ) {
            DrawCameraMeter( mShowsOrbitDistance ? GetDistanceMeter( camera ) : GetSpeedMeter( camera ), glm::min( mCameraMeterSeconds / kFadeSeconds, 1.0f ),
                { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight } );
            mCameraMeterSeconds -= io.DeltaTime;
        }
    }

    auto ViewportPanel::UpdateSceneContextMenu() -> void {
        const bool available{ mSceneImageHovered && !mPickingBlockedByOverlay && ImGui::IsWindowHovered() &&
                              !IsViewportWidgetActive() &&
                              ( mCursorTool != CursorTool::eSelect || ( !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() ) ) &&
                              !ImGui::GetDragDropPayload() && mEditorState->mActiveScene && mEditorState->mEditorRenderer };

        if ( mContextReady && !ImGui::IsMouseClicked( ImGuiMouseButton_Left ) &&
             !ImGui::IsMouseDown( ImGuiMouseButton_Right ) && !ImGui::IsKeyPressed( ImGuiKey_Escape ) &&
             ImGui::IsWindowFocused() ) {
            // Open under the same window/ID scope as BeginPopup, at the click
            // position rather than wherever the cursor moved during readback.
            ImGui::OpenPopup( mContextEntityID ? "##ViewportPanelEntityMenu" : "##ViewportPanelBackgroundMenu" );
        }

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
            mRightMouseGesture = available ? RightMouseGesture::ePendingClick : RightMouseGesture::eIdle;
            mRightClickScene = mEditorState->mActiveScene;
            // Invalidate any older result while a new camera/context gesture begins.
            mPickScene = nullptr;

            if ( available ) {
                ImGui::SetWindowFocus();
            }
        }

        if ( mRightMouseGesture == RightMouseGesture::eIdle ) {
            return;
        }

        const auto &io{ ImGui::GetIO() };
        if ( mRightClickScene != mEditorState->mActiveScene || !ImGui::IsWindowFocused() ||
             io.AppFocusLost || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            mRightMouseGesture = RightMouseGesture::eIdle;
            return;
        }

        constexpr auto button{ ImGuiMouseButton_Right };
        const bool navigationInput{ io.MouseWheel != 0 || io.KeyAlt ||
                                    ImGui::IsKeyDown( ImGuiKey_W ) || ImGui::IsKeyDown( ImGuiKey_A ) ||
                                    ImGui::IsKeyDown( ImGuiKey_S ) || ImGui::IsKeyDown( ImGuiKey_D ) ||
                                    ImGui::IsKeyDown( ImGuiKey_Q ) || ImGui::IsKeyDown( ImGuiKey_E ) };

        if ( ImGui::IsMouseDown( button ) ) {
            // Once navigation starts, capture may warp the cursor back. Keep ownership
            // of the gesture until release even if the pointer returns to its origin.
            if ( ImGui::IsMouseDragging( button ) || navigationInput ) {
                mRightMouseGesture = RightMouseGesture::eNavigate;
            }
            return;
        }

        const bool click{ mRightMouseGesture == RightMouseGesture::ePendingClick && available &&
                          ImGui::IsMouseReleased( button ) && !navigationInput };
        mRightMouseGesture = RightMouseGesture::eIdle;
        if ( !click ) {
            return;
        }

        // ImGui accumulates drag distance while held. Check the release position too
        // when the last motion and release arrive in the same frame.
        const auto mouse{ ImGui::GetMousePos() };
        const auto origin{ io.MouseClickedPos[button] };
        const core::float2 delta{ mouse.x - origin.x, mouse.y - origin.y };
        if ( glm::dot( delta, delta ) >= io.MouseDragThreshold * io.MouseDragThreshold ) {
            return;
        }

        if ( GetPicking( *mEditorState->mEditorRenderer ).RequestPick( renderer::ReadPixelViewportInfo{
                 .mX = mouse.x,
                 .mY = mouse.y,
                 .mViewportX = mViewport.mX,
                 .mViewportY = mViewport.mY,
                 .mViewportWidth = mViewport.mWidth,
                 .mViewportHeight = mViewport.mHeight } ) ) {
            mPickScene = mEditorState->mActiveScene;
            mPickRevision = mEditorState->GetRevision();
            mPickParent = false;
            mPickForContext = true;
            mContextPopupPosition = mouse;
        }
    }

    auto ViewportPanel::UpdateManipulation() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mEditorState->mSelectedEntity ) {
            return;
        }

        scene::Actor *currentSelection{ mEditorState->mSelectedEntity };

        if ( !currentSelection->IsValid() || !currentSelection->GetComponent<scene::TagComponent>().IsActive() ) {
            return;
        }

        ImGuizmo::SetOrthographic( mEditorState->mActiveCamera->IsOrthographic() );

        // ImGuizmo resolves its input window through the draw-list owner name.
        // ImGui can reallocate Window::Name when a localized title changes while
        // keeping the same ### ID, leaving _OwnerName pointing at the old buffer.
        // Refresh that pointer before ImGuizmo resolves the hovered window.
        auto *drawList{ ImGui::GetWindowDrawList() };
        drawList->_OwnerName = ImGui::GetCurrentWindow()->Name;

        ImGuizmo::SetDrawlist( drawList );
        ImGuizmo::SetRect( mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight );
    }

    auto ViewportPanel::DrawSceneButtonsOverlay() -> void {
        imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 10.0f, 5.0f } };
        imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 3.0f, 4.0f } };
        imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, Toolbar::kRounding * ImGui::GetFontSize() / 17.0f };

        constexpr SceneControlVisibility controls{};
        const float width{ GetSceneControlsWidth( controls ) };

        if ( width <= 0.0f ) {
            return;
        }

        ImGui::SetCursorPos( { mStartCursorPos.x + glm::max( 0.0f, ( mContentViewport.mWidth - width ) * 0.5f ), mStartCursorPos.y + 8.0f } );
        ImGui::BeginGroup();

        DrawSceneControls( *mEditorState, controls );

        ImGui::EndGroup();
        mPickingBlockedByOverlay |= ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled );
    }

    auto ViewportPanel::DrawToolbarBackground( const ImVec2 &defaultPosition, const ImVec2 &size, ImVec2 &offset ) -> ImVec2 {
        const float scale{ ImGui::GetFontSize() / 17.0f };
        const ImVec2 minimum{ mContentViewport.mX + 8.0f * scale, mContentViewport.mY + 8.0f * scale };
        const ImVec2 maximum{
            glm::max( minimum.x, mContentViewport.mX + mContentViewport.mWidth - size.x - 8.0f * scale ),
            glm::max( minimum.y, mContentViewport.mY + mContentViewport.mHeight - size.y - 8.0f * scale )
        };

        // Offsets follow UI scale; clamping keeps a moved toolbar reachable after resizing.
        const ImVec2 position{
            glm::clamp( defaultPosition.x + offset.x * scale, minimum.x, maximum.x ),
            glm::clamp( defaultPosition.y + offset.y * scale, minimum.y, maximum.y )
        };

        offset = { ( position.x - defaultPosition.x ) / scale, ( position.y - defaultPosition.y ) / scale };
        const ImVec2 end{ position.x + size.x, position.y + size.y };
        const float rounding{ Toolbar::kRounding * scale };

        ImGui::GetWindowDrawList()->AddRectFilled( { position.x + scale, position.y + 2.0f * scale },
            { end.x + scale, end.y + 2.0f * scale }, imgui::GetColorU32( imgui::ThemeColor::eShadow, kOverlayShadowOpacity ), rounding );

        // A window's color, but solid in themes whose windows let something through.
        auto background{ ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ) };
        background.w = 1.0f;
        ImGui::RenderFrame( position, end, ImGui::GetColorU32( background ), true, rounding );

        mPickingBlockedByOverlay |= ImRect{ position, end }.Contains( ImGui::GetMousePos() );
        return position;
    }

    auto ViewportPanel::DragToolbar( core::cstr id, const ImVec2 &minimum, const ImVec2 &size, ImVec2 &offset ) -> void {
        const auto dragID{ ImGui::GetID( id ) };
        const auto cursor{ ImGui::GetCursorScreenPos() };
        ImGui::SetCursorScreenPos( minimum );

        ImGui::InvisibleButton( id, size );

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            const float scale{ ImGui::GetFontSize() / 17.0f };
            const auto delta{ ImGui::GetIO().MouseDelta };
            offset.x += delta.x / scale;
            offset.y += delta.y / scale;
        }

        if ( ImGui::GetHoveredID() == dragID || ImGui::IsItemActive() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
            mPickingBlockedByOverlay = true;
        }

        ImGui::SetCursorScreenPos( cursor );
    }

    // The same tools in a column.
    auto ViewportPanel::DrawClassicTools( const ImVec2 &defaultPosition ) -> void {
        Toolbar toolbar{ ToolbarDirection::eVertical };
        toolbar.AddHandle();
        AddTransformTools( toolbar );
        toolbar.AddDivider();
        AddProjectionTool( toolbar );
        AddGridTool( toolbar );

        DrawToolbar( "##ClassicToolbarDrag", toolbar, true, defaultPosition, mClassicToolbarOffset );
    }

    auto ViewportPanel::ToggleCursorTool( const CursorTool tool ) -> void {
        SetCursorTool( mCursorTool == tool ? CursorTool::eSelect : tool );

        // Its settings, and the way to a first terrain.
        if ( mCursorTool == CursorTool::eLandscape ) {
            mEditorState->mOpen.mLandscape.Request( mEditorState->mTerrainTool.mMode );
        }
        else if ( mCursorTool == CursorTool::eTiles ) {
            mEditorState->mOpen.mTilePalette.Request( true );
        }
    }

    auto ViewportPanel::ToggleProjection() -> void {
        if ( mEditorState->mCommands.mRequestEditorProjection ) {
            mEditorState->mCommands.mRequestEditorProjection( IsOrthographic() ? scene::ProjectionType::ePerspective : scene::ProjectionType::eOrthographic );
        }
    }

    auto ViewportPanel::IsSnapping() const -> bool {
        return ImGui::GetIO().KeyCtrl != mEditorState->mViewSettings.mSnapsAlways;
    }

    auto ViewportPanel::IsOrthographic() const -> bool {
        return mEditorState->mActiveCamera && mEditorState->mActiveCamera->IsOrthographic();
    }

    auto ViewportPanel::GetPivotTooltipKey() const -> core::cstr {
        return mEditorState->mCenterPivot ? "viewport_center_pivot_manipulate_around_the_object_s_bounds_click_for"
                                          : "viewport_pivot_manipulate_around_the_entity_origin_click_for_center";
    }

    auto ViewportPanel::AddPointerTools( Toolbar &toolbar ) -> void {
        toolbar.Add( {
            .mId = "SceneSelect",
            .mIcon = ICON_MD_HIGHLIGHT_ALT,
            .mTooltip = MKT_LOC( "viewport_tool_select" ),
            .mClick = [this] { SetCursorTool( CursorTool::eSelect ); },
            .mIsActive = mCursorTool == CursorTool::eSelect,
        } );

        toolbar.Add( {
            .mId = "ScenePan",
            .mIcon = ICON_MD_PAN_TOOL,
            .mTooltip = MKT_LOC( "viewport_tool_pan" ),
            .mClick = [this] { SetCursorTool( CursorTool::ePan ); },
            .mIsActive = mCursorTool == CursorTool::ePan,
        } );
    }

    auto ViewportPanel::AddSpatialTools( Toolbar &toolbar ) -> void {
        toolbar.Add( {
            .mId = "SceneLandscape",
            .mIcon = ICON_MD_TERRAIN,
            .mTooltip = MKT_LOC( "terrain_brush_tooltip" ),
            .mClick = [this] { ToggleCursorTool( CursorTool::eLandscape ); },
            .mIsActive = mCursorTool == CursorTool::eLandscape,
        } );

        toolbar.Add( {
            .mId = "SceneGrabSoftBody",
            .mIcon = ICON_FA_HAND_BACK_FIST,
            .mTooltip = MKT_LOC( "viewport_tool_grab_soft_body" ),
            .mClick = [this] { ToggleCursorTool( CursorTool::eGrabSoftBody ); },
            .mIsActive = mCursorTool == CursorTool::eGrabSoftBody,
        } );
    }

    auto ViewportPanel::AddTileTool( Toolbar &toolbar ) -> void {
        toolbar.Add( {
            .mId = "SceneTiles",
            .mIcon = ICON_MDI_BRUSH,
            .mTooltip = MKT_LOC( "tiles_paint" ),
            .mClick = [this] { ToggleCursorTool( CursorTool::eTiles ); },
            .mIsActive = mCursorTool == CursorTool::eTiles,
        } );
    }

    auto ViewportPanel::AddTransformTools( Toolbar &toolbar ) -> void {
        auto &view{ mEditorState->mViewSettings };

        AddPointerTools( toolbar );
        toolbar.AddDivider();

        const auto addGizmo{ [this, &toolbar]( const core::cstr id, const eastl::string &icon, const imgui::GizmoType type, const core::cstr tooltipKey ) {
            toolbar.Add( {
                .mId = id,
                .mIcon = icon,
                .mTooltip = MKT_LOC( tooltipKey ),
                .mClick = [this, type] { SetGizmoType( type ); },
                .mIsActive = mCursorTool == CursorTool::eSelect && mGizmoType == type,
            } );
        } };

        addGizmo( "SceneTranslate", imgui::GetStringFromUnicode( 57523 ), imgui::GizmoType::eTranslation, "viewport_tool_move" );
        addGizmo( "SceneRotate", imgui::GetStringFromUnicode( 58423 ), imgui::GizmoType::eRotation, "viewport_tool_rotate" );
        addGizmo( "SceneScale", imgui::GetStringFromUnicode( 58165 ), imgui::GizmoType::eScale, "viewport_tool_scale" );

        if ( view.mAllowUniversalGizmo ) {
            addGizmo( "SceneUniversal", ICON_MD_CONTROL_CAMERA, imgui::GizmoType::eUniversal, "viewport_tool_universal" );
        }

        toolbar.Add( {
            .mId = "SceneBounds",
            .mIcon = imgui::GetStringFromUnicode( 59902 ),
            .mTooltip = MKT_LOC( "viewport_tool_bounds" ),
            .mClick = [&view] { view.mShowBounds = !view.mShowBounds; },
            .mIsActive = view.mShowBounds,
        } );

        toolbar.AddDivider();

        if ( mEditorState->mIsFlatWorkspace ) {
            AddTileTool( toolbar );
        }
        else {
            AddSpatialTools( toolbar );
        }

        toolbar.AddDivider();

        toolbar.Add( {
            .mId = "GizmoPivot",
            .mIcon = imgui::GetStringFromUnicode( mEditorState->mCenterPivot ? 58292 : 58293 ),
            .mLabel = MKT_LOC( mEditorState->mCenterPivot ? "viewport_toolbar_center" : "viewport_toolbar_pivot" ),
            .mTooltip = MKT_LOC( GetPivotTooltipKey() ),
            .mClick = [this] { mEditorState->mCenterPivot = !mEditorState->mCenterPivot; },
        } );

        const bool isWorld{ mGizmoMode == imgui::GizmoMode::eWorld };

        toolbar.Add( {
            .mId = "GizmoMode",
            .mIcon = isWorld ? ICON_MD_PUBLIC : ICON_MDI_CUBE_OUTLINE,
            .mLabel = MKT_LOC( isWorld ? "viewport_toolbar_world" : "viewport_toolbar_local" ),
            .mTooltip = MKT_LOC( isWorld ? "viewport_tool_world" : "viewport_tool_local" ),
            .mClick = [this, isWorld] { mGizmoMode = isWorld ? imgui::GizmoMode::eLocal : imgui::GizmoMode::eWorld; },
        } );

        toolbar.AddDivider();

        toolbar.Add( {
            .mId = "SceneSnap",
            .mIcon = ICON_MDI_ARROW_COLLAPSE_ALL,
            .mTooltip = MKT_LOC( "viewport_snap_settings" ),
            .mMenu = [this] { DrawSettingsMenu( "viewport_snap_settings", &ViewportPanel::DrawSnapSettings ); },
            .mMenuWidth = kToolbarMenuWidth,
        } );
    }

    auto ViewportPanel::AddProjectionTool( Toolbar &toolbar ) -> void {
        // There it is always flat.
        if ( mEditorState->mIsFlatWorkspace ) {
            return;
        }

        const bool orthographic{ IsOrthographic() };

        toolbar.Add( {
            .mId = "SceneProjection",
            .mIcon = ICON_MD_VIDEOCAM,
            .mLabel = MKT_LOC( orthographic ? "viewport_toolbar_orthographic" : "viewport_toolbar_perspective" ),
            .mTooltip = MKT_LOC( orthographic ? "viewport_tool_orthographic" : "viewport_tool_perspective" ),
            .mClick = [this] { ToggleProjection(); },
            .mMenu = [this] { DrawSettingsMenu( "viewport_camera_light_settings", &ViewportPanel::DrawCameraLightSettings ); },
            .mMenuWidth = kToolbarMenuWidth,
        } );
    }

    auto ViewportPanel::AddGridTool( Toolbar &toolbar ) -> void {
        auto &view{ mEditorState->mViewSettings };

        toolbar.Add( {
            .mId = "SceneGrid",
            .mIcon = ICON_MD_GRID_ON,
            .mTooltip = MKT_LOC( "viewport_show_grid" ),
            .mClick = [&view] { view.mShowGrid = !view.mShowGrid; },
            .mIsActive = view.mShowGrid,
        } );
    }

    auto ViewportPanel::AddViewSettingsTool( Toolbar &toolbar ) -> void {
        toolbar.Add( {
            .mId = "SceneViewSettings",
            .mIcon = ICON_MD_SETTINGS,
            .mTooltip = MKT_LOC( "viewport_scene_view_settings" ),
            .mMenu = [this] { DrawViewSettings(); },
            .mMenuWidth = kViewSettingsWidth,
        } );
    }

    auto ViewportPanel::GetViewTools() -> Toolbar {
        Toolbar toolbar{};
        auto &view{ mEditorState->mViewSettings };

        toolbar.Add( {
            .mId = "SceneAspect",
            .mIcon = ICON_MD_ASPECT_RATIO,
            .mLabel = GetAspectLabel( mAspectRatio ),
            .mTooltip = MKT_LOC( "viewport_toolbar_aspect_ratio" ),
            .mMenu = [this] { DrawAspectRatios(); },
        } );

        AddProjectionTool( toolbar );
        toolbar.AddDivider();
        AddGridTool( toolbar );

        toolbar.Add( {
            .mId = "SceneGizmos",
            .mIcon = ICON_MD_OPEN_WITH,
            .mTooltip = MKT_LOC( "viewport_show_gizmos" ),
            .mClick = [&view] { view.mShowGizmos = !view.mShowGizmos; },
            .mMenu = [this] { DrawSettingsMenu( "viewport_overlay_settings", &ViewportPanel::DrawOverlaySettings ); },
            .mMenuWidth = kToolbarMenuWidth,
            .mIsActive = view.mShowGizmos,
        } );

        auto *sceneRenderer{ mEditorState->mEditorRenderer };

        toolbar.Add( {
            .mId = "ScenePhysics",
            .mIcon = ICON_MD_BUG_REPORT,
            .mTooltip = MKT_LOC( "viewport_tool_physics" ),
            .mClick = [sceneRenderer] {
                EditRendererSettings( *sceneRenderer, []( renderer::SceneRenderSettings &settings ) {
                    settings.mView.mPhysicsDebug.mEnabled = !settings.mView.mPhysicsDebug.mEnabled;
                } );
            },
            .mMenu = [this] { DrawSettingsMenu( "viewport_physics_settings", &ViewportPanel::DrawPhysicsSettings ); },
            .mMenuWidth = kToolbarMenuWidth,
            .mIsActive = sceneRenderer && ( sceneRenderer->GetSettings().mView.mPhysicsDebug.mEnabled || sceneRenderer->GetSettings().mView.mPhysicsDebug.mVehicles.mEnabled ),
            .mIsEnabled = sceneRenderer != nullptr,
        } );

        toolbar.AddDivider();

        if ( view.mShowSettingsButton ) {
            AddViewSettingsTool( toolbar );
            toolbar.AddDivider();
        }

        const float fps{ ImGui::GetIO().Framerate };
        const float milliseconds{ fps > 0.0f ? 1000.0f / fps : 0.0f };

        toolbar.Add( {
            .mId = "SceneFrameTiming",
            .mIcon = imgui::GetStringFromUnicode( 60424 ),
            .mLabel = mShowFrameTime ? string::Format( "{:.2f} ms", milliseconds ) : string::Format( "{:.0f} FPS", fps ),
            // Room for both units, so that switching them doesn't move the toolbar.
            .mWidestLabel = "999.99 ms",
            .mTooltip = MKT_LOC( mShowFrameTime ? "viewport_show_fps" : "viewport_show_frame_time" ),
            .mClick = [this] { mShowFrameTime = !mShowFrameTime; },
            .mAlwaysShowsLabel = true,
        } );

        return toolbar;
    }

    auto ViewportPanel::DrawToolbar( const core::cstr dragId, const Toolbar &toolbar, const bool compact, const ImVec2 &defaultPosition, ImVec2 &offset ) -> void {
        const auto size{ toolbar.GetSize( compact ) };
        const auto minimum{ DrawToolbarBackground( defaultPosition, size, offset ) };

        if ( toolbar.Draw( minimum, compact ) ) {
            mPickingBlockedByOverlay = true;
        }
        else {
            DragToolbar( dragId, minimum, size, offset );
        }
    }

    auto ViewportPanel::DrawToolbars() -> void {
        MKT_BEGIN_PROFILER();

        if ( mEditorState->mIsImmersive ) {
            mToolbarsBottom = 0.0f;
            return;
        }

        const auto cursor{ ImGui::GetCursorPos() };
        const core::f32 scale{ ImGui::GetFontSize() / 17.0f };
        const core::f32 margin{ kToolbarMargin * scale };
        const core::f32 row{ Toolbar::kHeight * scale + margin };
        const core::f32 top{ margin + ( mEditorState->mViewSettings.mShowViewportControls ? Toolbar::kHeight * scale : 0.0f ) };

        // The tools edit a scene, the view settings are there without one.
        const bool showTools{ mEnableUtilityOverlay && mEditorState->HasWorkspace() && mEditorState->mEditorRenderer &&
                              mEditorState->mEditorRenderer->IsRenderAvailable() };

        if ( mEditorState->mViewSettings.mToolsLayout == EditorState::ViewSettings::ToolsLayout::eClassic ) {
            mToolbarsBottom = top + row;

            if ( mEditorState->mViewSettings.mShowSettingsButton ) {
                DrawClassicViewSettings( top );
            }

            if ( showTools ) {
                DrawClassicTools( { mContentViewport.mX + margin, mContentViewport.mY + top } );
            }
        }
        else {
            Toolbar tools{};

            if ( showTools ) {
                AddTransformTools( tools );
            }

            const auto view{ GetViewTools() };
            const auto getWidth{ [&]( const bool compact ) {
                return 2.0f * margin + view.GetSize( compact ).x + ( showTools ? tools.GetSize( compact ).x + margin : 0.0f );
            } };

            // In a narrow viewport the labels go first, then the toolbars take a row each.
            const bool compact{ getWidth( false ) > mContentViewport.mWidth };
            const bool stacked{ showTools && getWidth( compact ) > mContentViewport.mWidth };
            const core::f32 left{ mContentViewport.mX + margin };
            const core::f32 right{ mContentViewport.mX + mContentViewport.mWidth - margin - view.GetSize( compact ).x };
            const core::f32 firstRow{ mContentViewport.mY + top };

            if ( showTools ) {
                DrawToolbar( "##TransformToolbarDrag", tools, compact, { left, firstRow }, mTransformToolbarOffset );
            }

            DrawToolbar( "##ViewToolbarDrag", view, compact, { glm::max( left, right ), stacked ? firstRow + row : firstRow }, mViewToolbarOffset );
            mToolbarsBottom = top + ( stacked ? 2.0f * row : row );
        }

        ImGui::SetCursorPos( cursor );
        ImGui::Dummy( { 0, 0 } );
    }

    auto ViewportPanel::DrawManipulationGizmos() -> void {
        MKT_BEGIN_PROFILER();
        scene::Actor *currentSelection{ mEditorState->mSelectedEntity };

        // A right click that cancelled G, R or S doesn't also turn the camera.
        if ( mModalHoldsRightMouse ) {
            mModalHoldsRightMouse = ImGui::IsMouseDown( ImGuiMouseButton_Right );
            mPickingBlockedByOverlay |= mModalHoldsRightMouse;
        }

        if ( currentSelection == nullptr || !currentSelection->IsValid() || currentSelection->HasComponent<scene::GroupComponent>() || !currentSelection->GetComponent<scene::TagComponent>().IsActive() ) {
            mModalTransform.Reset();
            mVertexSnap.reset();
            CommitGizmoUndo();
            mDraggingGizmo = false;
            mGizmoMeshBounds.clear();
            return;
        }

        scene::TransformComponent &transformComponent{ currentSelection->GetComponent<scene::TransformComponent>() };
        scene::TextComponent *screenText{};

        core::float4x4 cameraView{ mEditorState->mActiveCamera->GetViewMatrix() };
        core::float4x4 cameraProjection{ mEditorState->mActiveCamera->GetProjection() };
        ImGuizmo::SetOrthographic( mEditorState->mActiveCamera->IsOrthographic() );

        if ( currentSelection->HasComponent<scene::TextComponent>() ) {
            const auto &text{ currentSelection->GetComponent<scene::TextComponent>() };

            if ( !text.IsWorldText() && mEditorState->mEditorRenderer ) {
                screenText = &currentSelection->GetComponent<scene::TextComponent>();
                const auto dimensions{ InferDimensions( mEditorState->mEditorRenderer->GetRenderResolution() ) };
                const auto width{ dimensions.first };
                const auto height{ dimensions.second };

                cameraView = core::float4x4{ 1.0f };
                cameraProjection = glm::ortho( 0.0f, width, height, 0.0f, -1.0f, 1.0f );
                ImGuizmo::SetOrthographic( true );
            }
            else if ( text.GetCamera() ) {
                cameraView = text.GetCamera()->GetViewMatrix();
                cameraProjection = text.GetCamera()->GetProjection();
                ImGuizmo::SetOrthographic( text.GetCamera()->IsOrthographic() );
            }
        }

        ++mGizmoBoundsFrame;

        if ( mGizmoDragRevision != mEditorState->GetRevision() || !ImGuizmo::IsUsing() ) {
            mDraggingGizmo = false;
        }

        core::float3 localCenter{ mDraggingGizmo ? mGizmoDragCenter : core::float3{} };

        // Text alignment affects its anchor, but rotation always uses its bounds center.
        const bool centerText{ mGizmoType == imgui::GizmoType::eRotation && currentSelection->HasComponent<scene::TextComponent>() };

        // The selection's box in its own space: its centre is the pivot when Bounds center is on,
        // and it is what rests on surfaces when G slides or End drops the selection.
        core::float3 minimum{};
        core::float3 maximum{};
        bool hasBounds{};

        if ( !mDraggingGizmo ) {
            const auto include = [&]( const core::float3 &point ) {
                if ( !hasBounds ) {
                    minimum = maximum = point;
                    hasBounds = true;
                }
                else {
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }
            };
            const auto gather = [&]( auto &&self, const scene::Actor &entity, const core::float4x4 &relative ) -> void {
                if ( !entity.GetComponent<scene::TagComponent>().IsActive() ) {
                    return;
                }

                if ( !screenText && entity.HasComponent<scene::MeshComponent>() ) {
                    const auto &mesh{ entity.GetComponent<scene::MeshComponent>() };

                    if ( mesh.HasMesh() ) {
                        const auto *node = mesh.GetMesh();
                        auto linear{ relative };
                        linear[3] = core::float4{ 0, 0, 0, 1 };
                        const auto id{ entity.GetComponent<scene::TagComponent>().GetGuid() };
                        const auto entry{ mGizmoMeshBounds.try_emplace( id ) };
                        auto &cached{ entry.first->second };
                        const bool changed{ entry.second || cached.mModel != mesh.GetModel() ||
                                            cached.mMeshIndex != node->GetMeshIndex() || cached.mTransform != linear };
                        bool posed{};

                        if ( entity.HasComponent<scene::SkinnedMeshRenderer>() && !node->GetSkinningVertices().empty() ) {
                            const auto *animator{ mEditorState->mActiveScene->GetAnimation().Find( entity.GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID() ) };

                            if ( animator && !animator->GetJointModelMatrices( node->GetSkinBinding().mRigIndex ).empty() ) {
                                const auto &pose{ animator->GetJointModelMatrices( node->GetSkinBinding().mRigIndex ) };
                                bool poseChanged{ cached.mPose.size() != pose.size() };

                                for ( core::usize joint{}; !poseChanged && joint < pose.size(); ++joint ) {
                                    poseChanged = cached.mPose[joint] != pose[joint];
                                }
                                // Reuse unchanged poses. During animation, transform cached joint
                                // influence boxes instead of skinning every vertex for the gizmo.
                                // These conservative bounds follow animation and IK in O(joints);
                                // their center may differ slightly from a tight per-vertex box.
                                if ( !changed && cached.mPosed && !poseChanged ) {
                                    posed = true;
                                }
                                else {
                                    eastl::vector<core::float4x4> palette( node->GetSkinBinding().mJoints.size() );

                                    if ( animation::BuildSkinningPalette( node->GetSkinBinding(),
                                             { pose.data(), pose.size() }, palette ) ) {
                                        cached.mBounds = node->GetSkinnedBounds( palette, linear );
                                        cached.mPose.resize( pose.size() );

                                        for ( core::usize joint{}; joint < pose.size(); ++joint ) {
                                            cached.mPose[joint] = pose[joint];
                                        }

                                        posed = true;
                                    }
                                }
                            }
                        }

                        if ( !posed ) {
                            if ( changed || cached.mPosed ) {
                                cached.mBounds = node->GetTransformedBounds( linear );
                            }

                            cached.mPose.clear();
                        }

                        cached.mModel = mesh.GetModel();
                        cached.mMeshIndex = node->GetMeshIndex();
                        cached.mTransform = linear;
                        cached.mPosed = posed;
                        cached.mFrame = mGizmoBoundsFrame;
                        // Translation moves the cached bounds without changing their extents.
                        math::GizmoBounds meshBounds{ cached.mBounds };
                        meshBounds.mMinimum += core::float3{ relative[3] };
                        meshBounds.mMaximum += core::float3{ relative[3] };

                        if ( meshBounds.HasExtent() ) {
                            include( meshBounds.mMinimum );
                            include( meshBounds.mMaximum );
                        }
                    }
                }

                if ( entity.HasComponent<scene::TextComponent>() ) {
                    const auto &text = entity.GetComponent<scene::TextComponent>();

                    if ( text.HasFont() && text.IsWorldText() == ( screenText == nullptr ) ) {
                        const auto layout{ text::LayoutText( *text.GetFont(), text.GetUnicodeContents(), text.GetLayoutOptions() ) };

                        if ( !layout.mGlyphs.empty() ) {
                            for ( core::f32 x: { layout.mMinimum.x, layout.mMaximum.x } ) {
                                for ( core::f32 y: { layout.mMinimum.y, layout.mMaximum.y } ) {
                                    include( core::float3{ relative * core::float4{ x, y, 0, 1 } } );
                                }
                            }
                        }
                    }
                }

                if ( screenText || !mEditorState->mTransformChildren ) {
                    return;// Only include descendants when they participate in the edit.
                }

                for ( const auto childID: entity.GetComponent<scene::RelationComponent>().GetChildren() ) {
                    if ( const auto *child{ mEditorState->mActiveScene->FindByID( childID ) } ) {
                        self( self, *child, relative * child->GetComponent<scene::TransformComponent>().GetTransform() );
                    }
                }
            };

            gather( gather, *currentSelection, core::float4x4{ 1.0f } );

            std::erase_if( mGizmoMeshBounds, [this]( const auto &entry ) {
                return entry.second.mFrame != mGizmoBoundsFrame;
            } );

            if ( hasBounds && ( mEditorState->mCenterPivot || centerText ) ) {
                localCenter = minimum * 0.5f + maximum * 0.5f;
            }
        }

        core::float4x4 parentWorld{ 1.0f };

        if ( const auto parentID = currentSelection->GetComponent<scene::RelationComponent>().GetParent(); !screenText && parentID ) {
            if ( const auto *parent = mEditorState->mActiveScene->FindByID( *parentID ) ) {
                parentWorld = parent->GetComponent<scene::TransformComponent>().GetWorldTransform();
            }
        }

        core::float4x4 objectTransform{ math::MakeGizmoTransform( screenText ? text::ScreenTextModel( screenText->GetScreenPlacement() ) : parentWorld * transformComponent.GetTransform(), localCenter ) };

        math::GizmoBounds pivotBounds{};
        pivotBounds.mMinimum = minimum - localCenter;
        pivotBounds.mMaximum = maximum - localCenter;

        if ( UpdateModalTransform( *currentSelection, objectTransform, localCenter, parentWorld, screenText != nullptr, pivotBounds ) ||
             UpdateVertexSnap( *currentSelection, objectTransform, localCenter, parentWorld, screenText != nullptr ) ) {
            return;
        }

        // Turning the universal gizmo off in the view settings falls back to moving.
        if ( mGizmoType == imgui::GizmoType::eUniversal && !mEditorState->mViewSettings.mAllowUniversalGizmo ) {
            mGizmoType = imgui::GizmoType::eTranslation;
        }

        const bool universal{ mGizmoType == imgui::GizmoType::eUniversal };
        ImGuizmo::MODE mode{ GetGizmoMode( mGizmoMode ) };
        ImGuizmo::OPERATION type{ GetGizmoType( mGizmoType ) };

        if ( screenText ) {
            if ( mGizmoType == imgui::GizmoType::eTranslation ) {
                type = ImGuizmo::OPERATION( ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y );
            }

            if ( mGizmoType == imgui::GizmoType::eRotation ) {
                type = ImGuizmo::ROTATE_Z;
            }

            if ( mGizmoType == imgui::GizmoType::eScale ) {
                type = ImGuizmo::OPERATION( ImGuizmo::SCALE_X | ImGuizmo::SCALE_Y );
            }

            if ( universal ) {
                type = ImGuizmo::OPERATION( ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y | ImGuizmo::ROTATE_Z | ImGuizmo::SCALE_XU | ImGuizmo::SCALE_YU );
            }
        }

        // Rotation handles must not recompose the mesh's scaled/sheared basis.
        // Apply their world-space delta to the exact centered object matrix instead.
        // The universal gizmo rotates when its ring is grabbed: the handle under the cursor before
        // the drag, then the one held during it.
        if ( universal && !mDraggingGizmo ) {
            mUniversalRotating = ImGuizmo::IsOver( ImGuizmo::ROTATE );
            mUniversalScaling = ImGuizmo::IsOver( ImGuizmo::SCALEU );
        }

        const bool rotating{ mGizmoType == imgui::GizmoType::eRotation || ( universal && mUniversalRotating ) };
        const auto centeredObject{ objectTransform };

        if ( rotating ) {
            objectTransform = math::MakeGizmoRotationFrame( centeredObject );
        }

        // Ctrl snaps rotation and scale by their steps ( ImGuizmo steps from the drag's start ).
        // Moves land on the world grid where its handles are world axes; otherwise they also step.
        const bool scaling{ !rotating && ( mGizmoType == imgui::GizmoType::eScale || ( universal && mUniversalScaling ) ) };
        const auto &snap{ mEditorState->mViewSettings.mSnap };
        const bool snapping{ IsSnapping() };
        const bool gridMove{ snapping && !rotating && !scaling && snap.mWorldGrid && mode == ImGuizmo::WORLD && !screenText };
        const core::float3 steps{ rotating ? snap.mRotate : scaling ? snap.mScale : snap.mMove };

        if ( !mDraggingGizmo ) {
            mGizmoDragStart = core::float3{ objectTransform[3] };
        }

        core::float4x4 delta{ 1.0f };
        ImGuizmo::Enable( !mPickingBlockedByOverlay || ImGuizmo::IsUsing() );
        const bool manipulated{ ImGuizmo::Manipulate( glm::value_ptr( cameraView ), glm::value_ptr( cameraProjection ),
            type, mode, glm::value_ptr( objectTransform ), glm::value_ptr( delta ), snapping && !gridMove ? glm::value_ptr( steps ) : nullptr ) };
        ImGuizmo::Enable( true );

        if ( ImGuizmo::IsUsing() && !mDraggingGizmo ) {
            mGizmoDragCenter = localCenter;
            mGizmoDragRevision = mEditorState->GetRevision();
            BeginGizmoUndo( currentSelection->GetComponent<scene::TagComponent>().GetGuid(), screenText != nullptr,
                rotating ? "undo_rotate" : scaling ? "undo_scale" : "undo_move" );
        }

        // Include the final changed frame on mouse release, but never rewrite a
        // transform merely because the mouse is resting on an active handle.
        if ( manipulated ) {
            if ( rotating ) {
                objectTransform = delta * centeredObject;
            }

            if ( gridMove ) {
                objectTransform[3] = core::float4{ SnapMove( mGizmoDragStart, core::float3{ objectTransform[3] }, snap ), 1.0f };
            }

            if ( core::float4x4 local{}; screenText && math::GizmoToLocalTransform( objectTransform, localCenter, parentWorld, local ) ) {
                text::SetScreenTextModel( screenText->GetScreenPlacement(), local );
            }
            else if ( !screenText ) {
                ApplyGizmoFrame( *currentSelection, objectTransform, localCenter, parentWorld );
            }
        }

        mDraggingGizmo = ImGuizmo::IsUsing();

        if ( !mDraggingGizmo ) {
            CommitGizmoUndo();
        }
    }

    auto ViewportPanel::GetModalTransformView() const -> ModalTransformView {
        const auto *camera{ mEditorState->mActiveCamera };
        return ModalTransformView{ .mView = camera->GetViewMatrix(), .mProjection = camera->GetProjection(),
            .mViewport = { mViewport.mX, mViewport.mY, mViewport.mWidth, mViewport.mHeight } };
    }

    auto ViewportPanel::ApplyGizmoFrame( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld ) -> void {
        core::float4x4 local{};

        if ( !math::GizmoToLocalTransform( frame, localCenter, parentWorld, local ) ) {
            return;
        }

        auto &transform{ actor.GetComponent<scene::TransformComponent>() };

        if ( transform.GetTransform() == local ) {
            mEditorState->mTransformEditRejected = false;
            return;
        }

        mEditorState->mActiveScene->SetLocalTransform( actor.GetComponent<scene::TagComponent>().GetGuid(), local, mEditorState->mTransformChildren );
        mEditorState->mTransformEditRejected = transform.GetTransform() != local;
    }

    // G, R and S over the scene, as in Blender ( ModalTransform ). While one runs it replaces the
    // gizmo and owns the mouse: picking, the context menu and the camera wait for it.
    auto ViewportPanel::DropToSurface( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld,
        const math::GizmoBounds &pivotBounds ) -> void {
        auto &world{ *mEditorState->mActiveScene };
        const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        const auto ignore{ CollectActorTree( world, id ) };
        constexpr core::float3 kUp{ 0.0f, 1.0f, 0.0f };
        const auto hit{ PickSurface( world, core::float3{ frame[3] }, -kUp * kDropDistance, kDropDistance, ignore ) };

        if ( !hit ) {
            return;
        }

        BeginGizmoUndo( id, false, "undo_move" );
        ApplyGizmoFrame( actor, RestOnSurface( frame, pivotBounds.mMinimum, pivotBounds.mMaximum, hit->mPosition, kUp ), localCenter, parentWorld );
        CommitGizmoUndo();
    }

    auto ViewportPanel::UpdateVertexSnap( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter, const core::float4x4 &parentWorld,
        bool screenText ) -> bool {
        auto &world{ *mEditorState->mActiveScene };
        const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        const auto mouseImGui{ ImGui::GetMousePos() };
        const core::float2 mouse{ mouseImGui.x, mouseImGui.y };
        const auto view{ GetModalTransformView() };
        const ScreenProjection project{ [&view]( const core::float3 &point, core::float2 &screen ) { return ProjectToScreen( view, point, screen ); } };
        const auto tree{ CollectActorTree( world, id ) };
        auto &drawList{ *ImGui::GetWindowDrawList() };

        if ( !mVertexSnap ) {
            const auto &io{ ImGui::GetIO() };
            const bool available{ !screenText && ImGui::IsKeyDown( ImGuiKey_V ) && mSceneImageHovered && !mPickingBlockedByOverlay &&
                                  ImGui::IsWindowHovered() && !IsViewportWidgetActive() && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt &&
                                  !ImGui::IsMouseDown( ImGuiMouseButton_Right ) && !ImGuizmo::IsUsing() };

            if ( !available ) {
                return false;
            }

            // The vertex that would be grabbed; clicking takes it.
            mPickingBlockedByOverlay = true;
            const auto vertex{ FindNearestVertex( world, tree, project, mouse, kVertexSourceRadius ) };
            core::float2 marker{};

            if ( vertex && ProjectToScreen( view, *vertex, marker ) ) {
                DrawVertexMarker( drawList, marker, imgui::GetColorU32( imgui::ThemeColor::eSnapSource ) );

                if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                    mVertexSnap = VertexSnapDrag{ .mActor = id, .mStart = frame, .mCenter = localCenter, .mVertex = *vertex };
                    BeginGizmoUndo( id, false, "undo_move" );
                }
            }

            return true;
        }

        mPickingBlockedByOverlay = true;
        const auto drag{ *mVertexSnap };

        // Escape or a right click puts it back; releasing the button keeps it.
        if ( drag.mActor != id || ImGui::IsKeyPressed( ImGuiKey_Escape, false ) || ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
            for ( const auto &[poseID, pose]: mGizmoUndoPoses ) {
                world.SetLocalTransform( poseID, pose, false );
            }

            mModalHoldsRightMouse = ImGui::IsMouseDown( ImGuiMouseButton_Right );
            mVertexSnap.reset();
            CommitGizmoUndo();
            return true;
        }

        if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            mVertexSnap.reset();
            CommitGizmoUndo();
            return true;
        }

        // The target: a vertex of the mesh under the cursor near the mouse, else the surface point
        // itself ( terrain and colliders have no vertices ).
        core::float3 origin{}, direction{};
        eastl::optional<core::float3> target{};

        if ( GetCursorRay( origin, direction ) ) {
            if ( const auto hit{ PickSurface( world, origin, direction, glm::length( direction ), tree ) } ) {
                const auto &registry{ world.GetRegistry() };

                if ( hit->mEntity != entt::null && registry.valid( hit->mEntity ) ) {
                    const auto other{ static_cast<core::u64>( registry.get<scene::TagComponent>( hit->mEntity ).GetGuid() ) };
                    target = FindNearestVertex( world, eastl::span<const core::u64>{ &other, 1 }, project, mouse, kVertexTargetRadius );
                }

                if ( !target ) {
                    target = hit->mPosition;
                }
            }
        }

        if ( target ) {
            auto moved{ drag.mStart };
            moved[3] = core::float4{ core::float3{ drag.mStart[3] } + *target - drag.mVertex, 1.0f };
            ApplyGizmoFrame( actor, moved, drag.mCenter, parentWorld );

            core::float2 marker{};

            if ( ProjectToScreen( view, *target, marker ) ) {
                DrawVertexMarker( drawList, marker, imgui::GetColorU32( imgui::ThemeColor::eSnapTarget ) );
            }
        }

        return true;
    }

    auto ViewportPanel::UpdateModalTransform( scene::Actor &actor, const core::float4x4 &frame, const core::float3 &localCenter,
        const core::float4x4 &parentWorld, bool screenText, const math::GizmoBounds &pivotBounds ) -> bool {
        const auto id{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        const auto mouse{ ImGui::GetMousePos() };
        const auto frameCount{ ImGui::GetFrameCount() };

        // One the viewport stopped updating ( another tool, another selection ) keeps where it got to.
        if ( mModalTransform.IsActive() && ( id != mModalActor || frameCount - mModalFrame > 1 ) ) {
            mModalTransform.Reset();
            CommitGizmoUndo();
        }

        if ( !mModalTransform.IsActive() ) {
            const auto &io{ ImGui::GetIO() };
            const bool available{ !screenText && mSceneImageHovered && !mPickingBlockedByOverlay && ImGui::IsWindowHovered() &&
                                  !IsViewportWidgetActive() && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
                                  !ImGui::IsAnyMouseDown() && !ImGuizmo::IsUsing() };
            if ( available && ImGui::IsKeyPressed( ImGuiKey_End, false ) ) {
                DropToSurface( actor, frame, localCenter, parentWorld, pivotBounds );
                return false;
            }

            const auto kind{ available ? ModalTransform::GetPressedKind() : eastl::nullopt };

            if ( !kind ) {
                return false;
            }

            mModalTransform.Begin( *kind, frame, { mouse.x, mouse.y }, pivotBounds.mMinimum, pivotBounds.mMaximum );
            mModalActor = id;
            mModalCenter = localCenter;
            BeginGizmoUndo( id, false, kModalUndoLabels[static_cast<core::usize>( *kind )] );
        }

        mModalFrame = frameCount;
        mPickingBlockedByOverlay = true;

        // Sliding over surfaces looks through the actor and what moves with it.
        const auto ignore{ CollectActorTree( *mEditorState->mActiveScene, id ) };
        const SurfaceProbe probe{ [this, &ignore]( const core::float3 &origin, const core::float3 &direction ) {
            return PickSurface( *mEditorState->mActiveScene, origin, direction, glm::length( direction ), ignore );
        } };

        const auto view{ GetModalTransformView() };
        const auto state{ mModalTransform.Update( view, { mouse.x, mouse.y }, IsSnapping(), mEditorState->mViewSettings.mSnap, probe ) };
        mGizmoUndoLabel = kModalUndoLabels[static_cast<core::usize>( mModalTransform.GetKind() )];

        if ( state == ModalTransform::State::eCancelled ) {
            // The poses from the start exactly, so the undo history gets nothing.
            for ( const auto &[poseID, pose]: mGizmoUndoPoses ) {
                mEditorState->mActiveScene->SetLocalTransform( poseID, pose, false );
            }

            if ( mGizmoUndoPoses.empty() ) {
                ApplyGizmoFrame( actor, mModalTransform.GetStartFrame(), mModalCenter, parentWorld );
            }

            mModalHoldsRightMouse = ImGui::IsMouseDown( ImGuiMouseButton_Right );
            CommitGizmoUndo();
            return true;
        }

        ApplyGizmoFrame( actor, mModalTransform.GetFrame(), mModalCenter, parentWorld );

        if ( state == ModalTransform::State::eConfirmed ) {
            CommitGizmoUndo();
            return true;
        }

        mModalTransform.Draw( *ImGui::GetWindowDrawList(), view, { mouse.x, mouse.y } );
        return true;
    }

    auto ViewportPanel::BeginGizmoUndo( core::u64 id, bool screenText, core::cstr labelKey ) -> void {
        // A drag that moves on to another actor without a release still records the first.
        CommitGizmoUndo();

        auto *world{ mEditorState->mActiveScene };

        if ( !world || !mEditorState->mUndo.IsRecording() ) {
            return;
        }

        mGizmoUndoActor = id;
        mGizmoUndoLabel = labelKey;

        if ( screenText ) {
            mGizmoUndoText = CaptureActors( *world, eastl::span<const core::u64>{ &id, 1 } );
        }
        else {
            mGizmoUndoPoses = CaptureLocalTransforms( *world, id );
        }
    }

    auto ViewportPanel::CommitGizmoUndo() -> void {
        const auto id{ mGizmoUndoActor };
        auto poses{ eastl::move( mGizmoUndoPoses ) };
        auto text{ eastl::move( mGizmoUndoText ) };

        mGizmoUndoActor = 0;
        mGizmoUndoPoses.clear();
        mGizmoUndoText.reset();

        auto *world{ mEditorState->mActiveScene };
        const auto *actor{ world && id != 0 ? world->FindByID( id ) : nullptr };

        if ( !actor ) {
            return;
        }

        eastl::string label{ MKT_LOC( mGizmoUndoLabel ) };
        label += " ";
        label += actor->GetComponent<scene::TagComponent>().GetTag();

        if ( text ) {
            if ( auto after{ CaptureActors( *world, eastl::span<const core::u64>{ &id, 1 } ) }; !( after == *text ) ) {
                mEditorState->mUndo.Push( *mEditorState, label, eastl::make_unique<ActorSnapshotCommand>( eastl::move( *text ), eastl::move( after ) ) );
            }

            return;
        }

        eastl::vector<TransformCommand::Record> records{};

        // Only poses that changed; an actor added during the drag has no start pose.
        for ( const auto &[poseID, after]: CaptureLocalTransforms( *world, id ) ) {
            const auto before{ eastl::find_if( poses.begin(), poses.end(), [poseID]( const auto &pose ) { return pose.first == poseID; } ) };

            if ( before != poses.end() && before->second != after ) {
                records.push_back( { .mID = poseID, .mBefore = before->second, .mAfter = after } );
            }
        }

        if ( !records.empty() ) {
            mEditorState->mUndo.Push( *mEditorState, label, eastl::make_unique<TransformCommand>( eastl::move( records ) ) );
        }
    }

    auto ViewportPanel::DrawOrientationAxis() -> void {
        MKT_BEGIN_PROFILER();
        auto *camera{ mEditorState->mActiveCamera };

        if ( !camera ) {
            return;
        }

        // Screen-space size follows the UI font, not the camera's FOV, lens or distance.
        // Upper anchors leave room for the toolbars.
        constexpr core::f32 kOrientationSizeScale{ 0.88f };
        constexpr core::f32 kOrientationEdgePadding{ 6.0f };

        const core::f32 scale{ glm::clamp( ImGui::GetFontSize() / 14.0f, 0.85f, 2.5f ) * kOrientationSizeScale };
        const core::f32 size{ 84.0f * scale };
        const core::f32 padding{ kOrientationEdgePadding * scale };

        if ( mContentViewport.mWidth < size + padding * 2.0f || mContentViewport.mHeight < size + mToolbarsBottom + padding ) {
            return;
        }

        using Anchor = EditorState::ViewSettings::OrientationAnchor;
        const auto &view{ mEditorState->mViewSettings };
        const auto anchor{ view.mToolsLayout == EditorState::ViewSettings::ToolsLayout::eClassic ? view.mClassicOrientationAnchor : view.mOrientationAnchor };
        const bool left{ anchor == Anchor::eBottomLeft || anchor == Anchor::eTopLeft };
        const bool top{ anchor == Anchor::eTopLeft || anchor == Anchor::eTopRight };
        const ImVec2 minimum{
            mContentViewport.mX + ( left ? padding : mContentViewport.mWidth - size - padding ),
            mContentViewport.mY + ( top ? mToolbarsBottom : mContentViewport.mHeight - size - padding )
        };
        const ImVec2 center{ minimum.x + size * 0.5f, minimum.y + size * 0.5f };
        const core::f32 armLength{ 26.0f * scale };

        const ImU32 colors[]{ imgui::GetColorU32( imgui::ThemeColor::eAxisX ), imgui::GetColorU32( imgui::ThemeColor::eAxisY ), imgui::GetColorU32( imgui::ThemeColor::eAxisZ ) };
        constexpr core::cstr labels[]{ "X", "Y", "Z", "-X", "-Y", "-Z" };
        constexpr core::cstr views[]{ "Right (+X)", "Top (+Y)", "Front (+Z)", "Left (-X)", "Bottom (-Y)", "Back (-Z)" };
        eastl::array<OrientationMarker, 6> markers{};

        for ( core::usize index{}; index < markers.size(); ++index ) {
            auto &marker{ markers[index] };
            marker.mOrder = index;
            marker.mPositive = index < 3;
            marker.mAxis[index % 3] = marker.mPositive ? 1.0f : -1.0f;

            // Transform directions (w=0), never positions. A perspective
            // projection would distort this orientation-only indicator.
            const core::float3 direction{ camera->GetViewMatrix() * core::float4{ marker.mAxis, 0.0f } };
            marker.mPosition = { center.x + direction.x * armLength, center.y - direction.y * armLength };
            marker.mDepth = direction.z;
            marker.mRadius = ( marker.mPositive ? 7.5f : 4.0f ) * scale;
            marker.mColor = colors[index % 3];
            marker.mLabel = labels[index];
            marker.mViewName = views[index];
        }

        // RH view space looks down -Z: draw distant markers first. Hit testing
        // walks the reverse order so overlapping axis ends select the visible one.
        eastl::sort( markers.begin(), markers.end(), []( const auto &a, const auto &b ) {
            return a.mDepth != b.mDepth ? a.mDepth < b.mDepth : a.mOrder < b.mOrder;
        } );

        const bool interactive{ camera == mEditorState->mEditorCamera && !ImGuizmo::IsUsing() &&
                                !ImGui::IsMouseDown( ImGuiMouseButton_Right ) && !ImGui::IsMouseDown( ImGuiMouseButton_Middle ) &&
                                !ImGui::GetDragDropPayload() };

        const ImVec2 cursor{ ImGui::GetCursorScreenPos() };
        ImGui::SetCursorScreenPos( minimum );
        ImGui::BeginDisabled( !interactive );
        ImGui::InvisibleButton( "##SceneOrientation", { size, size } );
        const bool hovered{ ImGui::IsItemHovered() };

        if ( ImGui::IsItemActivated() ) {
            mOrientationDragged = false;
        }

        const bool dragging{ ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) };
        const bool clicked{ ImGui::IsItemDeactivated() && hovered && !mOrientationDragged };

        if ( dragging ) {
            mOrientationDragged = true;
            const ImVec2 delta{ ImGui::GetIO().MouseDelta };
            const core::float3 forward{ camera->GetTargetForward() };
            const core::f32 yaw{ glm::atan2( forward.x, -forward.z ) + delta.x * 0.008f };
            const core::f32 pitch{ glm::clamp( glm::asin( glm::clamp( forward.y, -1.0f, 1.0f ) ) - delta.y * 0.008f,
                glm::radians( -89.9f ), glm::radians( 89.9f ) ) };
            // Respect the selected navigation mode and reset the spring together
            // with the view, so an axis drag cannot drift back afterward.
            camera->SetViewDirection( { glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), -glm::cos( yaw ) * glm::cos( pitch ) } );
        }

        mPickingBlockedByOverlay |= ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) || ImGui::IsItemActive();
        ImGui::EndDisabled();
        ImGui::SetCursorScreenPos( cursor );

        // Restoring an overlay cursor can cross the current content bounds in
        // a small viewport. Submit an item so ImGui accounts for that position.
        ImGui::Dummy( { 0, 0 } );
        const auto mouse{ ImGui::GetMousePos() };
        const OrientationMarker *highlighted{};

        if ( hovered ) {
            for ( auto it{ markers.rbegin() }; it != markers.rend(); ++it ) {
                const core::f32 x{ mouse.x - it->mPosition.x };
                const core::f32 y{ mouse.y - it->mPosition.y };

                if ( x * x + y * y <= it->mRadius * it->mRadius ) {
                    highlighted = &*it;
                    break;
                }
            }
        }

        auto *drawList{ ImGui::GetWindowDrawList() };
        drawList->PushClipRect( { mContentViewport.mX, mContentViewport.mY },
            { mContentViewport.mX + mContentViewport.mWidth, mContentViewport.mY + mContentViewport.mHeight }, true );

        // Keep the original unobtrusive axes: no disc, labelled positive ends
        // and small negative dots. The invisible hit area also supports dragging.
        for ( const auto &marker: markers ) {
            if ( marker.mPositive ) {
                drawList->AddLine( center, marker.mPosition, marker.mColor, 1.5f * scale );
            }
        }

        const core::f32 fontSize{ 11.0f * scale };

        for ( const auto &marker: markers ) {
            const bool selected{ highlighted == &marker };
            drawList->AddCircleFilled( marker.mPosition, marker.mRadius, marker.mPositive ? marker.mColor : ( marker.mColor & 0x00ffffffu ) | ( 150u << 24 ) );

            if ( selected ) {
                drawList->AddCircle( marker.mPosition, marker.mRadius + scale, imgui::GetColorU32( imgui::ThemeColor::eOverlayText ), 0, scale );
            }

            if ( marker.mPositive ) {
                const ImVec2 textSize{ ImGui::GetFont()->CalcTextSizeA( fontSize, 1000.0f, 0.0f, marker.mLabel ) };
                const ImVec2 textPosition{ glm::floor( marker.mPosition.x - textSize.x * 0.5f ), glm::floor( marker.mPosition.y - textSize.y * 0.5f ) };
                drawList->AddText( ImGui::GetFont(), fontSize, textPosition, imgui::GetColorU32( imgui::ThemeColor::eAxisText ), marker.mLabel );
            }
        }

        drawList->PopClipRect();

        if ( highlighted ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            mikoto::imgui::widget::ItemTooltip( MKT_LOC( "viewport_click_to_align_drag_to_rotate_using_the_selected_camera" ).c_str(), highlighted->mViewName );
        }

        if ( clicked && highlighted ) {
            core::float3 axis{ highlighted->mAxis };

            if ( glm::dot( camera->GetTargetForward(), -axis ) > 0.9999f ) {
                axis = -axis;
            }

            camera->TransitionViewDirection( -axis );
        }
    }

    // The settings button in the corner, apart from the vertical tools.
    auto ViewportPanel::DrawClassicViewSettings( const core::f32 top ) -> void {
        Toolbar toolbar{ ToolbarDirection::eVertical };
        AddViewSettingsTool( toolbar );

        const auto size{ toolbar.GetSize( true ) };
        const float margin{ kToolbarMargin * ImGui::GetFontSize() / 17.0f };
        const ImVec2 corner{ mContentViewport.mX + mContentViewport.mWidth - size.x - margin, mContentViewport.mY + top };

        // It stays in its corner.
        ImVec2 offset{};
        mPickingBlockedByOverlay |= toolbar.Draw( DrawToolbarBackground( corner, size, offset ), true );
    }

    auto ViewportPanel::DrawAspectRatios() -> void {
        for ( const auto &preset: kAspectPresets ) {
            if ( ImGui::MenuItem( GetAspectLabel( preset.mRatio ).c_str(), nullptr, mAspectRatio == preset.mRatio ) ) {
                mAspectRatio = preset.mRatio;
            }
        }
    }

    auto ViewportPanel::DrawViewSettings() -> void {
        SettingsForm form{};
        form.BeginPage( "viewport_scene_view_settings" );
        DrawToolbarSettings( form );
        DrawSceneSettings( form );
    }

    // One group, for a toolbar's arrow.
    auto ViewportPanel::DrawSettingsMenu( const core::cstr nameKey, void ( ViewportPanel::*draw )( SettingsForm & ) ) -> void {
        SettingsForm form{};
        form.BeginPage( nameKey );
        ( this->*draw )( form );
    }

    auto ViewportPanel::DrawSceneSettings( SettingsForm &form ) -> void {
        DrawSelectionSettings( form );
        DrawSnapSettings( form );
        DrawOverlaySettings( form );
        DrawCameraLightSettings( form );
        DrawSimulationSettings( form );
        DrawPhysicsSettings( form );
    }

    auto ViewportPanel::DrawToolbarSettings( SettingsForm &form ) -> void {
        using ToolsLayout = EditorState::ViewSettings::ToolsLayout;

        // In the order of ToolsLayout.
        static constexpr SettingOption kLayouts[]{
            { "viewport_tools_layout_default" },
            { "viewport_tools_layout_classic" },
        };

        auto &view{ mEditorState->mViewSettings };
        const EditorState::ViewSettings standard{};
        form.Heading( "viewport_toolbar_settings" );
        ( void )form.Choice( "viewport_tools_layout", view.mToolsLayout, standard.mToolsLayout, kLayouts );
        const bool isClassic{ view.mToolsLayout == ToolsLayout::eClassic };

        // The other layout has it in a toolbar.
        if ( isClassic ) {
            ( void )form.Row( "viewport_toolbar_aspect_ratio", mAspectRatio == 0.0f, nullptr, [this] {
                if ( imgui::widget::BeginDropdown( "##Value", GetAspectLabel( mAspectRatio ).c_str() ) ) {
                    DrawAspectRatios();
                    ImGui::EndCombo();
                }

                return false;
            }, [this] { mAspectRatio = 0.0f; } );
        }

        auto &anchor{ isClassic ? view.mClassicOrientationAnchor : view.mOrientationAnchor };
        ( void )form.List( "viewport_orientation_anchor", anchor, standard.mOrientationAnchor, "viewport_orientation_anchor_options" );
        ( void )form.Switch( "viewport_show_play_controls", view.mShowViewportControls, standard.mShowViewportControls );

        if ( form.Action( "viewport_moved_toolbars", "viewport_restore_toolbar_positions" ) ) {
            mTransformToolbarOffset = {};
            mViewToolbarOffset = {};
            mClassicToolbarOffset = {};
        }
    }

    auto ViewportPanel::DrawSelectionSettings( SettingsForm &form ) -> void {
        auto &view{ mEditorState->mViewSettings };
        form.Heading( "viewport_selection_settings" );
        ( void )form.List( "viewport_selection_mode", view.mSelectRoot, false, "viewport_entity_hierarchy_root" );

        // The first entry of the list is the center.
        bool usesOrigin{ !mEditorState->mCenterPivot };

        if ( form.List( "viewport_transform_pivot", usesOrigin, false, "viewport_bounds_center_entity_origin" ) ) {
            mEditorState->mCenterPivot = !usesOrigin;
        }
    }

    // Ctrl's steps while moving, turning or scaling with the gizmo or G, R and S.
    auto ViewportPanel::DrawSnapSettings( SettingsForm &form ) -> void {
        static constexpr SettingRange kMoveRange{
            .mMinimum = 0.01f,
            .mMaximum = 10.0f,
            .mFormat = "%.2f m",
        };
        static constexpr SettingRange kRotateRange{
            .mMinimum = 1.0f,
            .mMaximum = 90.0f,
            .mFormat = "%.1f°",
        };
        static constexpr SettingRange kScaleRange{ .mMinimum = 0.01f };

        auto &snap{ mEditorState->mViewSettings.mSnap };
        const TransformSnap standard{};
        form.Heading( "viewport_snap_settings" );
        ( void )form.Slider( "viewport_snap_move", snap.mMove, standard.mMove, kMoveRange );
        ( void )form.Slider( "viewport_snap_rotate", snap.mRotate, standard.mRotate, kRotateRange );
        ( void )form.Slider( "viewport_snap_scale", snap.mScale, standard.mScale, kScaleRange );
        ( void )form.Switch( "viewport_snap_always", mEditorState->mViewSettings.mSnapsAlways, false, "viewport_snap_always_help" );
        bool stepsFromStart{ !snap.mWorldGrid };

        if ( form.List( "viewport_snap_moves", stepsFromStart, !standard.mWorldGrid, "viewport_snap_moves_options", "viewport_snap_moves_help" ) ) {
            snap.mWorldGrid = !stepsFromStart;
        }
    }

    auto ViewportPanel::DrawOverlaySettings( SettingsForm &form ) -> void {
        static constexpr SettingRange kLineRange{
            .mMinimum = 1.0f,
            .mMaximum = 6.0f,
            .mFormat = "%.1f px",
        };

        auto &view{ mEditorState->mViewSettings };
        const EditorState::ViewSettings standard{};
        form.Heading( "viewport_overlay_settings" );
        ( void )form.Switch( "viewport_show_grid", view.mShowGrid, standard.mShowGrid );
        ( void )form.Switch( "viewport_show_icons", view.mShowIcons, standard.mShowIcons );
        ( void )form.Switch( "viewport_show_gizmos", view.mShowGizmos, standard.mShowGizmos );
        ( void )form.Switch( "viewport_show_gizmos_in_play_mode", view.mShowGizmosInPlayMode, standard.mShowGizmosInPlayMode );
        ( void )form.Switch( "viewport_allow_universal_gizmo", view.mAllowUniversalGizmo, standard.mAllowUniversalGizmo );
        ( void )form.Switch( "viewport_show_selected_wireframe", view.mShowSelectedWireframe, standard.mShowSelectedWireframe );
        ( void )form.Switch( "viewport_show_bounding_boxes", view.mShowBounds, standard.mShowBounds );
        ( void )form.Switch( "viewport_show_audio_listeners", view.mShowAudioListeners, standard.mShowAudioListeners, "viewport_show_audio_listeners_help" );
        ( void )form.Switch( "viewport_show_audio_listener_names", view.mShowAudioListenerNames, standard.mShowAudioListenerNames, "viewport_show_audio_listener_names_help" );
        ( void )form.Switch( "viewport_show_navigation", view.mShowNavigation, standard.mShowNavigation, "viewport_show_navigation_help" );
        ( void )form.Switch( "viewport_renderer_info", mEditorState->mShowRendererInfo, false );
        ( void )form.List( "viewport_gpu_overlay", mEditorState->mGpuOverlay, renderer::GpuOverlayDetail::eOff, "viewport_gpu_overlay_options", "viewport_gpu_overlay_help" );
        ( void )form.Slider( "viewport_line_width", view.mLineWidth, standard.mLineWidth, kLineRange );
    }

    auto ViewportPanel::DrawCameraLightSettings( SettingsForm &form ) -> void {
        static constexpr SettingRange kExposureRange{
            .mMinimum = -4.0f,
            .mMaximum = 20.0f,
            .mFormat = "EV %.1f",
        };

        auto &view{ mEditorState->mViewSettings };
        const EditorState::ViewSettings standard{};
        form.Heading( "viewport_camera_light_settings" );
        ( void )form.Switch( "viewport_show_camera_frustums", view.mShowCameraFrustums, standard.mShowCameraFrustums );
        ( void )form.Switch( "viewport_show_point_light_ranges", view.mShowPointLightRanges, standard.mShowPointLightRanges );
        ( void )form.Switch( "viewport_show_spot_light_ranges", view.mShowSpotLightRanges, standard.mShowSpotLightRanges );

        // The first entry of the list is the selected ones only.
        bool showsAlways{ !view.mCameraLightVolumesSelectedOnly };

        if ( form.List( "viewport_volume_visibility", showsAlways, false, "viewport_selected_only_always", "viewport_controls_enabled_camera_frustums_and_point_spot_light_ranges" ) ) {
            view.mCameraLightVolumesSelectedOnly = !showsAlways;
        }

        ( void )form.Switch( "viewport_fixed_exposure", view.mFixedExposure, standard.mFixedExposure, "viewport_fixed_exposure_help" );

        if ( view.mFixedExposure ) {
            ( void )form.Slider( "exposure_manual_ev", view.mFixedEv, standard.mFixedEv, kExposureRange );
        }

        ( void )form.Switch( "viewport_light_meter", view.mLightMeter, standard.mLightMeter, "viewport_light_meter_help" );
    }

    auto ViewportPanel::DrawSimulationSettings( SettingsForm &form ) -> void {
        auto &view{ mEditorState->mViewSettings };
        const EditorState::ViewSettings standard{};
        form.Heading( "viewport_animation_simulation_settings" );
        ( void )form.List( "viewport_cloth_vertices", view.mSoftBodyVertexVisibility, standard.mSoftBodyVertexVisibility, "viewport_cloth_vertices_options" );
        ( void )form.List( "viewport_wind_zones", view.mWindDebugView, standard.mWindDebugView, "viewport_wind_zone_modes", "viewport_wind_zones_hint" );
        ( void )form.List( "viewport_armature", view.mArmatureDebugMode, standard.mArmatureDebugMode, "viewport_armature_modes" );
    }

    auto ViewportPanel::DrawPhysicsSettings( SettingsForm &form ) -> void {
        if ( !mEditorState->mEditorRenderer ) {
            return;
        }

        auto settings{ mEditorState->mEditorRenderer->GetSettings() };
        auto &physics{ settings.mView.mPhysicsDebug };
        form.Heading( "viewport_physics_settings" );
        bool isEdited{ form.Switch( "viewport_show_physics_colliders", physics.mEnabled, false ) };
        isEdited |= form.List( "viewport_physics_collider_mode", physics.mSelectedOnly, false, "viewport_all_entities_selected_entity" );

        auto &vehicles{ physics.mVehicles };
        const physics::VehicleDebugDrawSettings standard{};
        form.Heading( "physics_debug_vehicles" );
        isEdited |= form.Switch( "physics_debug_vehicles_show", vehicles.mEnabled, false, "physics_debug_vehicles_help" );

        if ( vehicles.mEnabled ) {
            isEdited |= form.Switch( "physics_debug_vehicle_wheels", vehicles.mWheels, standard.mWheels );
            isEdited |= form.Switch( "physics_debug_vehicle_suspension", vehicles.mSuspension, standard.mSuspension, "physics_debug_vehicle_suspension_help" );
            isEdited |= form.Switch( "physics_debug_vehicle_contacts", vehicles.mContacts, standard.mContacts );
            isEdited |= form.Switch( "physics_debug_vehicle_forces", vehicles.mForces, standard.mForces, "physics_debug_vehicle_forces_help" );
            isEdited |= form.Switch( "physics_debug_vehicle_motion", vehicles.mMotion, standard.mMotion );
            isEdited |= form.Switch( "physics_debug_vehicle_numbers", vehicles.mNumbers, standard.mNumbers, "physics_debug_vehicle_numbers_help" );
        }

        form.Heading( "game_preview_title" );
        ( void )form.Switch( "physics_debug_in_game", mEditorState->mShowsPhysicsInGame, true, "physics_debug_in_game_help" );

        if ( isEdited ) {
            mEditorState->mEditorRenderer->ApplySettings( settings );
        }
    }

    auto ViewportPanel::DrawActorIcon( const scene::Actor &actor, ImVec2 center ) -> void {
        const float halfSize{ 0.5f * kSceneIconSize * ImGui::GetFontSize() };
        const ImVec2 minimum{ center.x - halfSize, center.y - halfSize };
        const ImVec2 maximum{ center.x + halfSize, center.y + halfSize };

        if ( !ImGui::IsRectVisible( minimum, maximum ) ) {
            return;
        }

        const auto name{ GetActorIcon( actor ) };

        if ( name.empty() ) {
            return;
        }

        if ( const auto texture{ mIcons.GetTexture( name ) } ) {
            ImGui::GetWindowDrawList()->AddImage( imgui::ImGuiService::Get()->GetTextureID( texture ), minimum, maximum );
        }
    }

    // Past the end of the line, on the side it points to, so that the name never covers the line.
    static auto DrawLineName( ImDrawList &draw, const ImVec2 from, const ImVec2 to, const eastl::string &name, const ImU32 color ) -> void {
        const auto textSize{ ImGui::CalcTextSize( name.c_str() ) };
        const core::float2 halfSize{ textSize.x * 0.5f + kLineNamePadding.x, textSize.y * 0.5f + kLineNamePadding.y };
        const core::float2 along{ to.x - from.x, to.y - from.y };
        const auto length{ glm::length( along ) };

        // A line that points at the camera has no side: its name goes above.
        const auto direction{ length > 1.0f ? along / length : core::float2{ 0.0f, -1.0f } };
        const auto center{ core::float2{ to.x, to.y } + direction * ( halfSize + kLineNameGap ) };
        const ImVec2 minimum{ glm::floor( center.x - halfSize.x ), glm::floor( center.y - halfSize.y ) };
        const ImVec2 maximum{ minimum.x + halfSize.x * 2.0f, minimum.y + halfSize.y * 2.0f };

        draw.AddRectFilled( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground ), kLineNameRounding );
        draw.AddText( { minimum.x + kLineNamePadding.x, minimum.y + kLineNamePadding.y }, color, name.c_str() );
    }

    auto ViewportPanel::DrawAudioListenerNames() -> void {
        const auto &settings{ mEditorState->mViewSettings };
        const auto *scene{ mEditorState->mActiveScene };

        if ( !scene || !mEditorState->mActiveCamera || !settings.mShowAudioListenerNames ) {
            return;
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );

        for ( const auto &listener: renderer::GetAudioListenerViews( *scene, settings.mShowAudioListeners, mEditorState->mSelectedEntityID ) ) {
            const auto origin{ GetScreenPosition( listener.mPosition ) };

            const auto drawName = [&]( const core::float3 &end, const eastl::string &name, const ImU32 color ) {
                if ( const auto tip{ GetScreenPosition( end ) } ) {
                    DrawLineName( *draw, origin.value_or( *tip ), *tip, name, color );
                }
            };

            for ( const auto &arrow: listener.mArrows ) {
                const auto name{ MKT_LOC( kListenerArrowKeys[static_cast<core::usize>( arrow.mType )] ) };
                const auto color{ ImGui::ColorConvertFloat4ToU32( { arrow.mColor.r, arrow.mColor.g, arrow.mColor.b, arrow.mColor.a } ) };
                const bool isVelocity{ arrow.mType == renderer::AudioListenerArrowType::eVelocity };
                drawName( listener.mPosition + arrow.mVector, isVelocity ? string::Format( "{} {:.1f} m/s", name, listener.mSpeed ) : string::Format( "{}", name ), color );
            }

            for ( const auto &sound: listener.mSounds ) {
                if ( const auto *actor{ scene->FindByID( sound.mActorID ) } ) {
                    const auto &name{ actor->GetComponent<scene::TagComponent>().GetTag() };
                    drawName( sound.mPosition, string::Format( "{} {:.0f} dB", name, sound.mDecibels ), imgui::GetColorU32( imgui::ThemeColor::eOverlayText ) );
                }
            }
        }

        draw->PopClipRect();
    }

    auto ViewportPanel::FindFocusPoint() const -> eastl::optional<FocusPoint> {
        const auto *camera{ mEditorState->mActiveCamera };
        core::float3 origin{};
        core::float3 direction{};

        if ( !mPanelIsHovered || !camera || !mEditorState->mActiveScene || !GetCursorRay( origin, direction ) ) {
            return {};
        }

        const auto hit{ PickSurface( *mEditorState->mActiveScene, origin, direction, glm::length( direction ) ) };

        if ( !hit ) {
            return {};
        }

        // The view looks along -Z.
        const auto distance{ -( camera->GetViewMatrix() * core::float4{ hit->mPosition, 1.0f } ).z };
        return FocusPoint{ .mPosition = ImGui::GetMousePos(), .mDistance = distance };
    }

    // Each stands above the one before.
    auto ViewportPanel::DrawReadouts() -> void {
        const ImVec2 minimum{ mViewport.mX, mViewport.mY };
        const ImVec2 end{ mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight };
        const auto &renderer{ *mEditorState->mEditorRenderer };
        const auto &diagnostics{ GetDiagnostics( renderer ) };
        const auto view{ renderer.GetSettings().mView };
        const auto *camera{ mEditorState->mActiveCamera };
        auto bottom{ end.y };

        if ( const auto reading{ diagnostics.GetLightMeterReading() }; reading && mLightMeterPoint ) {
            bottom = DrawLightMeter( *reading, minimum, end,
                { minimum.x + mLightMeterPoint->x * mViewport.mWidth, minimum.y + mLightMeterPoint->y * mViewport.mHeight } );
        }

        if ( !camera ) {
            return;
        }

        if ( view.mFinalImage == renderer::FinalImageType::eDepthOfField ) {
            bottom = DrawFocusReadout( diagnostics.GetFocus(), camera->GetDepthOfFieldSettings(), FindFocusPoint(), minimum, { end.x, bottom } );
        }

        if ( mEditorState->mActiveScene ) {
            ( void )DrawVehicleReadout( *mEditorState->mActiveScene, view.mPhysicsDebug, *camera, minimum, end, bottom );
        }
    }

    auto ViewportPanel::DrawSceneAnnotations() -> void {
        const auto &settings = mEditorState->mViewSettings;
        auto *scene = mEditorState->mActiveScene;

        if ( !scene || !mEditorState->mActiveCamera ||
             ( !settings.mShowIcons && !settings.mShowSelectedWireframe ) ) {
            return;
        }

        auto *draw = ImGui::GetWindowDrawList();
        draw->PushClipRect( { mViewport.mX, mViewport.mY }, { mViewport.mX + mViewport.mWidth, mViewport.mY + mViewport.mHeight }, true );
        const auto vp = mEditorState->mActiveCamera->GetViewProjection();

        const auto project = [&]( core::float4 p ) -> ImVec2 {
            p /= p.w;
            return { mViewport.mX + ( p.x * 0.5f + 0.5f ) * mViewport.mWidth,
                mViewport.mY + ( 0.5f - p.y * 0.5f ) * mViewport.mHeight };
        };

        const auto line = [&]( core::float3 a, core::float3 b, ImU32 color, float width = 0.0f ) {
            core::float4 p = vp * float4( a, 1 );
            core::float4 q = vp * float4( b, 1 );

            // Clip all six planes before dividing: large light ranges and far
            // frustums must not generate enormous screen-space line coordinates.
            constexpr core::float4 planes[]{
                { 1, 0, 0, 1 },
                { -1, 0, 0, 1 },
                { 0, 1, 0, 1 },
                { 0, -1, 0, 1 },
                { 0, 0, 1, 0 },
                { 0, 0, -1, 1 }
            };

            for ( const auto &plane: planes ) {
                const float da{ glm::dot( p, plane ) };
                const float db{ glm::dot( q, plane ) };

                if ( ( da < 0 && db < 0 ) ) {
                    return;
                }

                if ( ( da < 0 ) != ( db < 0 ) ) {
                    const auto intersection{ glm::mix( p, q, da / ( da - db ) ) };

                    if ( da < 0 ) {
                        p = intersection;
                    }
                    else {
                        q = intersection;
                    }
                }
            }

            if ( p.w <= 0 || q.w <= 0 ) {
                return;
            }

            draw->AddLine( project( p ), project( q ), color, width > 0.0f ? width : settings.mLineWidth );
        };

        if ( settings.mShowIcons ) {
            for ( const auto handle: GetIconActors( *scene ) ) {
                const auto *actor{ scene->FindByHandle( handle ) };

                if ( !actor || !actor->GetComponent<scene::TagComponent>().IsActive() ) {
                    continue;
                }

                const auto position{ vp * actor->GetComponent<scene::TransformComponent>().GetWorldTransform()[3] };

                if ( position.w > 0 && position.z >= 0 && position.z <= position.w ) {
                    DrawActorIcon( *actor, project( position ) );
                }
            }

            mIcons.SubmitUploads();
        }

        // The selected actor and all below it.
        eastl::vector<core::u64> selected{};

        if ( settings.mShowSelectedWireframe && settings.mArmatureDebugMode != renderer::ArmatureDebugMode::eArmatureOnly && mEditorState->mSelectedEntityID != 0 ) {
            selected.push_back( mEditorState->mSelectedEntityID );
        }

        // BuildSkinningPalette initializes every entry before a successful palette is read.
        // Reuse the storage; static meshes never need it filled.
        eastl::vector<core::float4x4> palette{};

        for ( core::usize index{}; index < selected.size(); ++index ) {
            const auto *actor{ scene->FindByID( selected[index] ) };

            if ( !actor ) {
                continue;
            }

            const auto &entity{ *actor };

            for ( const auto child: entity.GetComponent<scene::RelationComponent>().GetChildren() ) {
                selected.push_back( child );
            }

            if ( !entity.GetComponent<scene::TagComponent>().IsActive() ) {
                continue;
            }

            const auto world{ entity.GetComponent<scene::TransformComponent>().GetWorldTransform() };

            if ( !entity.HasComponent<scene::MeshComponent>() || !entity.GetComponent<scene::MeshComponent>().HasMesh() ) {
                continue;
            }

            const auto *mesh = entity.GetComponent<scene::MeshComponent>().GetMesh();
            const animation::Animator *animator{};
            bool skinned{};

            if ( entity.HasComponent<scene::SkinnedMeshRenderer>() ) {
                animator = scene->GetAnimation().Find( entity.GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID() );

                if ( animator ) {
                    const auto &pose = animator->GetJointModelMatrices( mesh->GetSkinBinding().mRigIndex );
                    palette.resize( mesh->GetSkinBinding().mJoints.size() );
                    skinned = animation::BuildSkinningPalette( mesh->GetSkinBinding(), { pose.data(), pose.size() }, palette );
                }
            }

            const auto &vertices = mesh->GetCollisionVertices();
            const auto &indices = mesh->GetCollisionIndices();
            const auto &skin = mesh->GetSkinningVertices();

            eastl::vector<core::float3> positions{};
            positions.reserve( vertices.size() );

            for ( core::usize i = 0; i < vertices.size(); ++i ) {
                const auto p = skinned && i < skin.size() ? animation::SkinVertexPosition( skin[i], palette ) : vertices[i];
                positions.push_back( float3( world * float4( p, 1 ) ) );
            }

            for ( core::usize i{}; i + 2 < indices.size(); i += 3 ) {
                if ( indices[i] >= positions.size() || indices[i + 1] >= positions.size() || indices[i + 2] >= positions.size() ) {
                    continue;
                }

                for ( int edge = 0; edge < 3; ++edge ) {
                    line( positions[indices[i + edge]], positions[indices[i + ( edge + 1 ) % 3]], imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, kColliderLineOpacity ) );
                }
            }
        }

        draw->PopClipRect();
    }
}// namespace mikoto::editor
