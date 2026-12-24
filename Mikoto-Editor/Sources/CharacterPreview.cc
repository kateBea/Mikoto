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

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Animation/AnimationWorld.hh>

#include <Application/CharacterPreview.hh>
#include <Application/RendererTools.hh>
#include <Application/SceneUndo.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Component.hh>
#include <Scene/GameView.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr core::f32 kOrbitSpeed{ 0.35f };
    static constexpr core::f32 kSteepestPitch{ 85.0f };
    // A notch of the wheel changes the distance by this share.
    static constexpr core::f32 kZoomStep{ 0.12f };
    static constexpr core::f32 kNearest{ 0.2f };
    static constexpr core::f32 kFarthest{ 60.0f };
    // The view shows this much more than the character.
    static constexpr core::f32 kFrameMargin{ 1.7f };
    static constexpr core::f32 kLongestStep{ 0.1f };
    // The meshes arrive over several frames, and the view follows them for so many.
    static constexpr core::i32 kFramesToFit{ 30 };

    static constexpr core::f32 kSunIntensity{ 60000.0f };
    static constexpr core::float3 kSunDirection{ -0.4f, -0.8f, -0.45f };
    static constexpr core::float3 kBackground{ 0.055f, 0.06f, 0.07f };

    static constexpr core::f32 kBoneWidth{ 1.5f };
    static constexpr core::f32 kJointRadius{ 2.5f };
    static constexpr core::f32 kBonePickRadius{ 9.0f };
    static constexpr core::f32 kHandleRadius{ 7.0f };

    CharacterPreview::CharacterPreview() = default;

    CharacterPreview::~CharacterPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto CharacterPreview::Initialize() -> void {
        mWorld = eastl::make_unique<scene::World>( "Character preview" );

        auto &light{ mWorld->CreateActor( "Sun" )->AddComponent<scene::LightComponent>() };
        light.SetActiveType( renderer::LightType::eDirectional );
        auto &sun{ light.Get<renderer::DirectionalLight>() };
        sun.SetDirection( kSunDirection.x, kSunDirection.y, kSunDirection.z );
        sun.SetIntensity( kSunIntensity );
        sun.SetIsShadowCaster( true );

        mRenderer = renderer::ISceneRenderer::Create()
                        .SetName( "Character preview" )
                        .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
                        .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                        .Build();
        EditRendererSettings( *mRenderer, []( renderer::SceneRenderSettings &settings ) {
            settings.mAmbientOcclusion.mMethod = renderer::AmbientOcclusionMethod::eNone;
            settings.mView.mInfiniteGrid = true;
        } );
        mRenderer->Initialize();
    }

    auto CharacterPreview::SetModel( const filesystem::Path &path ) -> void {
        if ( path == mModelPath ) {
            return;
        }

        // One that is still loading is not in the world yet; its order is called off instead.
        if ( mCharacter != 0 ) {
            ( void )mWorld->CancelQueuedActor( mCharacter );
            mWorld->RemoveActor( mCharacter );
            mCharacter = 0;
        }

        mModelPath = path;
        mFramesToFit = kFramesToFit;
    }

    auto CharacterPreview::GetAnimator() -> animation::Animator * {
        return const_cast<animation::Animator *>( std::as_const( *this ).GetAnimator() );
    }

    auto CharacterPreview::FindAnimatorComponent() const -> scene::AnimatorComponent * {
        auto *actor{ mCharacter != 0 ? mWorld->FindByID( mCharacter ) : nullptr };
        return actor && actor->HasComponent<scene::AnimatorComponent>() ? &actor->GetComponent<scene::AnimatorComponent>() : nullptr;
    }

    auto CharacterPreview::GetAnimator() const -> const animation::Animator * {
        const auto *component{ FindAnimatorComponent() };
        return component ? std::as_const( *mWorld ).GetAnimation().Find( component->GetAnimatorID() ) : nullptr;
    }

    // The character stands at the world's origin, so a point of the model is a place in the world.
    auto CharacterPreview::SetGoal( const eastl::string_view name, const core::float3 &point ) -> void {
        if ( auto *component{ FindAnimatorComponent() } ) {
            component->SetGoal( { .mName = eastl::string{ name }, .mPoint = core::double3{ point } } );
        }
    }

    auto CharacterPreview::ClearGoal( const eastl::string_view name ) -> void {
        if ( auto *component{ FindAnimatorComponent() } ) {
            component->RemoveGoal( name );
        }
    }

    auto CharacterPreview::GetGoal( const eastl::string_view name ) const -> eastl::optional<core::float3> {
        const auto *component{ FindAnimatorComponent() };

        for ( const auto &goal: component ? component->GetGoals() : eastl::vector<scene::AnimatorGoal>{} ) {
            if ( name == eastl::string_view{ goal.mName } ) {
                return core::float3{ goal.mPoint };
            }
        }

        return {};
    }

    auto CharacterPreview::DrawCapsule( const core::float3 &start, const core::float3 &end, const core::f32 radius, const ImU32 color ) const -> void {
        const auto first{ Project( start ) };
        const auto last{ Project( end ) };
        // The radius on screen, measured across the view at each end.
        const auto across{ glm::inverse( mCamera.GetViewProjection() ) * core::float4{ 1.0f, 0.0f, 0.0f, 0.0f } };
        const auto right{ glm::normalize( core::float3{ across } ) * radius };
        const auto firstSide{ Project( start + right ) };
        const auto lastSide{ Project( end + right ) };

        if ( !first || !last || !firstSide || !lastSide ) {
            return;
        }

        const auto size{ []( const ImVec2 &center, const ImVec2 &side ) {
            return glm::length( core::float2{ side.x - center.x, side.y - center.y } );
        } };
        const auto firstRadius{ size( *first, *firstSide ) };
        const auto lastRadius{ size( *last, *lastSide ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( mOrigin, { mOrigin.x + mSize.x, mOrigin.y + mSize.y }, true );
        draw->AddCircle( *first, firstRadius, color );
        draw->AddCircle( *last, lastRadius, color );

        const core::float2 way{ last->x - first->x, last->y - first->y };

        if ( const auto length{ glm::length( way ) }; length > 1.0f ) {
            const core::float2 normal{ -way.y / length, way.x / length };

            for ( const auto side: { -1.0f, 1.0f } ) {
                draw->AddLine( { first->x + normal.x * firstRadius * side, first->y + normal.y * firstRadius * side },
                    { last->x + normal.x * lastRadius * side, last->y + normal.y * lastRadius * side }, color );
            }
        }

        draw->PopClipRect();
    }

    auto CharacterPreview::GetModelPath() const -> const filesystem::Path & {
        return mModelPath;
    }

    auto CharacterPreview::IsHovered() const -> bool {
        return mHovered;
    }

    // Looks at all of the character, once its meshes are there.
    auto CharacterPreview::Frame() -> void {
        const auto bounds{ scene::GetActorBounds( *mWorld, mCharacter ) };

        if ( !bounds.mIsValid ) {
            return;
        }

        mTarget = ( bounds.mMinimum + bounds.mMaximum ) * 0.5f;
        mDistance = glm::clamp( glm::length( bounds.mMaximum - bounds.mMinimum ) * kFrameMargin, kNearest, kFarthest );
        --mFramesToFit;
    }

    auto CharacterPreview::PlaceCamera( const ImVec2 size ) -> void {
        const auto yaw{ glm::radians( mYaw ) };
        const auto pitch{ glm::radians( mPitch ) };
        const core::float3 offset{ glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), glm::cos( yaw ) * glm::cos( pitch ) };
        mCamera.SetViewportSize( size.x, size.y );
        mCamera.LookAt( mTarget + offset * mDistance, mTarget );

        auto look{ kDefaultViewLook };
        look.mClearFlags = scene::CameraClearFlags::eClearColor;
        look.mClearColor = core::float4{ kBackground, 1.0f };
        mCamera.SetLook( look );
    }

    // In the middle of the picture.
    auto CharacterPreview::DrawMessage( const eastl::string &text ) const -> void {
        const auto extent{ ImGui::CalcTextSize( text.c_str() ) };
        ImGui::GetWindowDrawList()->AddText( { mOrigin.x + ( mSize.x - extent.x ) * 0.5f, mOrigin.y + ( mSize.y - extent.y ) * 0.5f },
            ImGui::GetColorU32( ImGuiCol_TextDisabled ), text.c_str() );
    }

    auto CharacterPreview::Draw( const ImVec2 size, const core::f32 seconds ) -> void {
        mOrigin = ImGui::GetCursorScreenPos();
        mSize = size;

        if ( size.x < 1.0f || size.y < 1.0f ) {
            return;
        }

        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Character preview", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
        mHovered = ImGui::IsItemHovered();
        auto *draw{ ImGui::GetWindowDrawList() };
        const ImVec2 corner{ mOrigin.x + size.x, mOrigin.y + size.y };

        if ( mModelPath.IsEmpty() ) {
            draw->AddRectFilled( mOrigin, corner, imgui::GetColorU32( imgui::ThemeColor::eViewportEmpty ) );
            DrawMessage( MKT_LOC( "character_preview_empty" ) );
            return;
        }

        const auto &io{ ImGui::GetIO() };

        if ( ImGui::IsItemActive() ) {
            mYaw -= io.MouseDelta.x * kOrbitSpeed;
            mPitch = glm::clamp( mPitch + io.MouseDelta.y * kOrbitSpeed, -kSteepestPitch, kSteepestPitch );
        }

        if ( mHovered && io.MouseWheel != 0.0f ) {
            mDistance = glm::clamp( mDistance * ( 1.0f - io.MouseWheel * kZoomStep ), kNearest, kFarthest );
        }

        try {
            if ( !mWorld ) {
                Initialize();
            }

            // The world loads the model in the background and builds the character once it is there.
            if ( mCharacter == 0 ) {
                mCharacter = NewActorGuid( *mWorld );
                mWorld->PushActor( { .mName = "Character", .mModelAsset = asset::AssetRef<asset::Model>{ mModelPath }, .mGuid = mCharacter } );
            }

            mWorld->Update( glm::clamp( seconds, 0.0f, kLongestStep ) );

            if ( mFramesToFit > 0 ) {
                Frame();
            }

            PlaceCamera( size );
            mRenderer->PrepareView( { .mWorld = mWorld.get(), .mCamera = &mCamera } );
            mRenderer->Render();
            mError.clear();
        } catch ( const std::exception &exception ) {
            mError = exception.what();
        }

        if ( const auto image{ mRenderer ? mRenderer->GetFinalImage() : nullptr } ) {
            draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( image ), mOrigin, corner );
        }

        if ( const auto progress{ mWorld ? mWorld->GetModelCreationProgress( mCharacter ) : eastl::nullopt } ) {
            if ( progress->mError.empty() ) {
                DrawMessage( MKT_LOC( "character_preview_loading" ) );
            }
            else {
                mError = progress->mError;
            }
        }

        if ( !mError.empty() ) {
            draw->AddText( mOrigin, imgui::GetColorU32( imgui::ThemeColor::eError ), mError.c_str() );
        }
    }

    auto CharacterPreview::Project( const core::float3 &point ) const -> eastl::optional<ImVec2> {
        const auto clip{ mCamera.GetViewProjection() * core::float4{ point, 1.0f } };

        if ( clip.w <= 0.0f ) {
            return {};
        }

        return ImVec2{ mOrigin.x + ( clip.x / clip.w * 0.5f + 0.5f ) * mSize.x, mOrigin.y + ( 0.5f - clip.y / clip.w * 0.5f ) * mSize.y };
    }

    auto CharacterPreview::DrawBones( const core::i32 selected ) const -> void {
        const auto *animator{ GetAnimator() };

        if ( !animator ) {
            return;
        }

        const auto &joints{ animator->GetJointModelMatrices() };
        const auto parents{ animator->GetModel()->GetSkeleton()->GetOzzSkeleton()->joint_parents() };
        const auto bone{ imgui::GetColorU32( imgui::ThemeColor::eOverlayText ) };
        const auto chosen{ imgui::GetColorU32( imgui::ThemeColor::eGizmoActive ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( mOrigin, { mOrigin.x + mSize.x, mOrigin.y + mSize.y }, true );

        for ( core::usize joint{}; joint < joints.size(); ++joint ) {
            const auto end{ Project( core::float3{ joints[joint][3] } ) };
            const auto parent{ parents[joint] };
            const auto color{ static_cast<core::i32>( joint ) == selected ? chosen : bone };

            if ( !end ) {
                continue;
            }

            if ( const auto start{ parent >= 0 ? Project( core::float3{ joints[parent][3] } ) : eastl::nullopt } ) {
                draw->AddLine( *start, *end, parent == selected ? chosen : bone, kBoneWidth );
            }

            draw->AddCircleFilled( *end, static_cast<core::i32>( joint ) == selected ? kJointRadius * 2.0f : kJointRadius, color );
        }

        draw->PopClipRect();
    }

    auto CharacterPreview::FindBoneUnderPointer() const -> core::i32 {
        const auto *animator{ GetAnimator() };
        auto found{ animation::kInvalidJointID };

        if ( !animator || !mHovered ) {
            return found;
        }

        const auto pointer{ ImGui::GetMousePos() };
        const auto &joints{ animator->GetJointModelMatrices() };
        auto nearest{ kBonePickRadius };

        for ( core::usize joint{}; joint < joints.size(); ++joint ) {
            if ( const auto place{ Project( core::float3{ joints[joint][3] } ) } ) {
                const auto distance{ glm::length( core::float2{ place->x - pointer.x, place->y - pointer.y } ) };

                if ( distance < nearest ) {
                    nearest = distance;
                    found = static_cast<core::i32>( joint );
                }
            }
        }

        return found;
    }

    auto CharacterPreview::DragHandle( const core::cstr id, core::float3 &point, const ImU32 color, const core::cstr label ) -> bool {
        const auto place{ Project( point ) };

        if ( !place ) {
            return false;
        }

        imgui::widget::PlacedButton( id, { place->x - kHandleRadius, place->y - kHandleRadius }, { place->x + kHandleRadius, place->y + kHandleRadius } );
        const auto active{ ImGui::IsItemActive() };
        const auto hovered{ ImGui::IsItemHovered() };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddCircleFilled( *place, active || hovered ? kHandleRadius : kHandleRadius * 0.75f, color );
        draw->AddCircle( *place, kHandleRadius, imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline ) );

        if ( label && ( active || hovered ) ) {
            draw->AddText( { place->x + kHandleRadius * 1.5f, place->y - ImGui::GetTextLineHeight() * 0.5f }, imgui::GetColorU32( imgui::ThemeColor::eOverlayText ), label );
        }

        const auto delta{ ImGui::GetIO().MouseDelta };

        if ( !active || ( delta.x == 0.0f && delta.y == 0.0f ) ) {
            return false;
        }

        // Across the view at the point's own depth: its place on screen moves with the pointer.
        const auto toClip{ mCamera.GetViewProjection() };
        auto clip{ toClip * core::float4{ point, 1.0f } };
        clip.x += delta.x / mSize.x * 2.0f * clip.w;
        clip.y -= delta.y / mSize.y * 2.0f * clip.w;
        const auto moved{ glm::inverse( toClip ) * clip };
        point = core::float3{ moved } / moved.w;
        return true;
    }
}// namespace mikoto::editor
