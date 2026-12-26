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

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Profiler.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiDocumentSystem.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    static constexpr eastl::string_view kUiDocumentSystemName{ "Ui.Documents" };

    static auto GetTargetOf( const scene::World &world, const u64 owner, const scene::UiDocumentComponent &component ) -> UiTargetId {
        return component.mSpace == scene::UiDocumentSpace::eWorld ? GetPanelTarget( &world, owner ) : world.GetScreen();
    }

    auto UiDocumentSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kUiDocumentSystemName, [] { return eastl::make_unique<UiDocumentSystem>(); } );
    }

    auto UiDocumentSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kUiDocumentSystemName );
    }

    // After scripts and simulation: what they changed this frame shows this frame.
    auto UiDocumentSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::ePublish;
    }

    auto UiDocumentSystem::Sync( scene::World &world, const u64 owner, const bool active, const scene::UiDocumentComponent &component ) -> UiDocument * {
        auto *service{ RmlUiService::GetPtr() };

        if ( !service ) {
            return nullptr;
        }

        const auto target{ GetTargetOf( world, owner, component ) };
        auto *document{ service->FindDocument( &world, owner ) };

        // A new file or space is a new document.
        if ( document ) {
            const auto &description{ document->GetDescription() };

            if ( eastl::string_view{ description.mPath } != eastl::string_view{ component.mPath } || description.mTarget != target ) {
                service->CloseDocument( document->GetId() );
                document = nullptr;
            }
        }

        if ( component.mSpace == scene::UiDocumentSpace::eWorld ) {
            service->SetTargetSize( target, component.mResolution );
            service->SetTargetWorld( target, &world );
        }

        const auto visible{ component.mVisible && active };

        if ( !document ) {
            if ( component.mPath.empty() ) {
                return nullptr;
            }

            const auto id{ service->OpenDocument( UiDocumentDescription{
                .mPath = component.mPath,
                .mTarget = target,
                .mWorld = &world,
                .mOwner = owner,
                .mOrder = component.mOrder,
                .mVisible = visible,
            } ) };

            return service->GetDocument( id );
        }

        if ( document->IsVisible() != visible ) {
            document->SetVisible( visible );
        }

        if ( document->GetDescription().mOrder != component.mOrder ) {
            document->SetOrder( component.mOrder );
        }

        return document;
    }

    auto UiDocumentSystem::Resolve( scene::World &world, scene::Actor &actor ) -> UiDocument * {
        if ( !actor.HasComponent<scene::UiDocumentComponent>() ) {
            return nullptr;
        }

        const auto &tag{ actor.GetComponent<scene::TagComponent>() };
        return Sync( world, tag.GetGuid(), tag.IsActive(), actor.GetComponent<scene::UiDocumentComponent>() );
    }

    auto UiDocumentSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto *service{ RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        auto &world{ frame.mWorld };
        ankerl::unordered_dense::set<u64> owners{};

        for ( const auto [entity, component, tag]: world.GetRegistry().view<scene::UiDocumentComponent, scene::TagComponent>().each() ) {
            owners.insert( tag.GetGuid() );
            ( void )Sync( world, tag.GetGuid(), tag.IsActive(), component );
        }

        // Components removed since the last update leave their documents behind: close them.
        eastl::vector<UiDocumentId> orphans{};

        for ( const auto &[id, document]: service->GetDocuments() ) {
            const auto &description{ document->GetDescription() };

            if ( description.mWorld == &world && description.mOwner != 0 && !owners.contains( description.mOwner ) ) {
                orphans.push_back( id );
            }
        }

        for ( const auto id: orphans ) {
            service->CloseDocument( id );
        }
    }

    auto UiDocumentSystem::OnActorDestroying( scene::World &world, scene::Actor &actor ) -> void {
        auto *service{ RmlUiService::GetPtr() };

        if ( !service || !actor.HasComponent<scene::UiDocumentComponent>() ) {
            return;
        }

        const auto owner{ actor.GetComponent<scene::TagComponent>().GetGuid() };

        if ( const auto *document{ service->FindDocument( &world, owner ) } ) {
            service->CloseDocument( document->GetId() );
        }

        if ( actor.GetComponent<scene::UiDocumentComponent>().mSpace == scene::UiDocumentSpace::eWorld ) {
            service->RemoveTarget( GetPanelTarget( &world, owner ) );
        }
    }

    auto UiDocumentSystem::OnClear( scene::World &world ) -> void {
        if ( auto *service{ RmlUiService::GetPtr() } ) {
            service->RemoveWorld( &world );
        }
    }

    auto UiDocumentSystem::Detach( scene::World &world ) -> void {
        OnClear( world );
    }

}// namespace mikoto::ui
