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

#ifndef MIKOTO_UI_UI_DOCUMENT_SYSTEM_HH
#define MIKOTO_UI_UI_DOCUMENT_SYSTEM_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/WorldSystem.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::scene {
    class Actor;
    struct UiDocumentComponent;
}// namespace mikoto::scene

namespace mikoto::ui {

    class UiDocument;

    /**
     * Opens the documents of a world's UiDocumentComponents and keeps them as the components say:
     * the file, visibility ( with the actor's ), order and space. A world's documents close with
     * it; the Play copy opens its own, and the editor's Game view shows the world it draws.
     */
    class UiDocumentSystem final : public scene::WorldSystem {
    public:
        auto Detach( scene::World &world ) -> void override;
        auto OnClear( scene::World &world ) -> void override;
        auto Update( scene::WorldFrame &frame ) -> void override;
        auto OnActorDestroying( scene::World &world, scene::Actor &actor ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        static auto Register() -> void;
        static auto Unregister() -> void;

        /** The open document of an actor's component, opened now if it is not yet ( scripts can
         * reach it before the system's first update ); null without a component or a file. */
        MKT_NODISCARD static auto Resolve( scene::World &world, scene::Actor &actor ) -> UiDocument *;

    private:
        // [Internal usage]
        static auto Sync( scene::World &world, core::u64 owner, bool active, const scene::UiDocumentComponent &component ) -> UiDocument *;
    };

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_DOCUMENT_SYSTEM_HH
