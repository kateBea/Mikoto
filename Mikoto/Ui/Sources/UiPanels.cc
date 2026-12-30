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

#include <EASTL/algorithm.h>

#include <glm/gtc/matrix_transform.hpp>

#include <Core/Profiler.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    auto GetPanelModel( const scene::UiDocumentComponent &panel, const float4x4 &actorWorld ) -> float4x4 {
        const auto resolution{ glm::max( float2{ panel.mResolution }, float2{ 1.0f } ) };
        const auto metresPerPixel{ panel.mWorldSize / resolution };

        // Pixels grow right and down; the panel's Y grows up from its centre.
        const auto corner{ glm::translate( float4x4{ 1.0f }, float3{ -panel.mWorldSize.x * 0.5f, panel.mWorldSize.y * 0.5f, 0.0f } ) };
        return actorWorld * corner * glm::scale( float4x4{ 1.0f }, float3{ metresPerPixel.x, -metresPerPixel.y, 1.0f } );
    }

    auto FeedPanelInput( scene::World &world, const scene::Camera &camera, const float2 uv, const UiInputFrame &view ) -> UiPanelPointer {
        MKT_BEGIN_PROFILER();

        auto *service{ RmlUiService::GetPtr() };

        if ( !service ) {
            return {};
        }

        struct Panel {
            UiTargetId mTarget{};
            float2 mPointer{};// 0..1 across the panel
            f32 mDistance{};  // along the view ray, 0 at the near plane, 1 at the far
            bool mHit{};
        };

        eastl::vector<Panel> panels{};
        const auto viewProjection{ camera.GetViewProjection() };
        const float2 ndc{ uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f };

        for ( const auto [entity, component, transform, tag]:
            world.GetRegistry().view<scene::UiDocumentComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( component.mSpace != scene::UiDocumentSpace::eWorld || !component.mInteractive ) {
                continue;
            }

            Panel panel{ .mTarget = GetPanelTarget( &world, tag.GetGuid() ) };

            // The view ray in the panel's pixels: unproject the near and far points, then find
            // where the segment crosses the panel's plane ( z = 0 ).
            if ( component.mVisible && tag.IsActive() && view.mInside ) {
                const auto inverse{ glm::inverse( viewProjection * GetPanelModel( component, transform.GetWorldTransform() ) ) };
                auto nearPoint{ inverse * float4{ ndc, 0.0f, 1.0f } };
                auto farPoint{ inverse * float4{ ndc, 1.0f, 1.0f } };
                nearPoint /= nearPoint.w;
                farPoint /= farPoint.w;

                const auto dz{ farPoint.z - nearPoint.z };
                const auto t{ dz != 0.0f ? -nearPoint.z / dz : -1.0f };
                const auto pixel{ float2{ glm::mix( nearPoint, farPoint, t ) } };
                const auto pointer{ pixel / glm::max( float2{ component.mResolution }, float2{ 1.0f } ) };

                panel.mHit = t >= 0.0f && t <= 1.0f && pointer.x >= 0.0f && pointer.y >= 0.0f && pointer.x <= 1.0f && pointer.y <= 1.0f;
                panel.mPointer = pointer;
                panel.mDistance = t;
            }

            panels.push_back( panel );
        }

        const Panel *nearest{};

        for ( const auto &panel: panels ) {
            if ( panel.mHit && ( !nearest || panel.mDistance < nearest->mDistance ) ) {
                nearest = &panel;
            }
        }

        const auto isTyping{ [service]( const Panel &panel ) { return service->WantsKeyboard( panel.mTarget ); } };
        const auto *typing{ eastl::find_if( panels.begin(), panels.end(), isTyping ) };
        const auto *keyboard{ typing != panels.end() ? typing : nearest };

        for ( const auto &panel: panels ) {
            auto frame{ view };
            const auto hovered{ &panel == nearest };

            frame.mInside = hovered;
            frame.mPointer = panel.mPointer;
            frame.mKeyboard = &panel == keyboard && view.mKeyboard;
            frame.mWheel = hovered ? view.mWheel : 0.0f;

            service->FeedInput( panel.mTarget, frame );
        }

        return UiPanelPointer{
            .mOverPanel = nearest != nullptr,
            .mOverElement = nearest && service->WantsPointer( nearest->mTarget ),
            .mIsTyping = eastl::any_of( panels.begin(), panels.end(), isTyping ),
        };
    }

    auto FeedViewInput( scene::World *world, const scene::Camera *camera, const UiInputFrame &view ) -> UiViewInput {
        MKT_BEGIN_PROFILER();

        auto *service{ RmlUiService::GetPtr() };

        if ( !service ) {
            return {};
        }

        const auto target{ world ? world->GetScreen() : kScreenTarget };
        auto screen{ view };
        screen.mKeyboard = false;
        service->FeedInput( target, screen );

        const auto screenPointer{ service->WantsPointer( target ) };
        UiPanelPointer panels{};

        if ( world && camera ) {
            auto panelView{ view };
            panelView.mInside = view.mInside && !screenPointer;
            panelView.mKeyboard = view.mKeyboard && !service->WantsKeyboard( target );
            panels = FeedPanelInput( *world, *camera, view.mPointer, panelView );
        }

        const auto isTyping{ service->WantsKeyboard( target ) };

        if ( view.mKeyboard && ( isTyping || !( panels.mOverPanel || panels.mIsTyping ) ) ) {
            service->FeedKeys( target );
        }

        return UiViewInput{
            .mPointer = screenPointer || panels.mOverElement,
            .mKeyboard = panels.mIsTyping || service->WantsKeyboard( target ),
        };
    }

}// namespace mikoto::ui
