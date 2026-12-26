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

#include <Core/String.hh>
#include <Scene/World.hh>

#include <Sequencer/SequenceOverlay.hh>
#include <Ui/RmlUiService.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    // Above anything a game is likely to show.
    static constexpr i32 kOrder{ 10'000 };

    // The text sits in the lower part of the picture, where subtitles are looked for, at about a
    // twentieth of its height.
    static constexpr cstr kDocument{ R"(<rml>
<head>
<style>
body {
    width: 100%;
    height: 100%;
    margin: 0;
    pointer-events: none;
    font-family: "Open Sans";
}
#fade {
    position: absolute;
    left: 0;
    top: 0;
    width: 100%;
    height: 100%;
    background-color: black;
    opacity: 0;
}
#subtitle {
    position: absolute;
    left: 15%;
    right: 15%;
    bottom: 8%;
    text-align: center;
    font-size: 4.5vh;
    color: white;
    white-space: pre-line;
    font-effect: outline( 2px black );
    opacity: 0;
}
</style>
</head>
<body>
<div id="fade"></div>
<div id="subtitle"></div>
</body>
</rml>)" };

    SequenceOverlay::~SequenceOverlay() {
        Close();
    }

    auto SequenceOverlay::Show( scene::World &world, const SequenceScreen &screen ) -> void {
        auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        const auto blank{ screen == SequenceScreen{} };

        if ( !mDocument ) {
            if ( blank ) {
                return;
            }

            mDocument = service->OpenDocument( ui::UiDocumentDescription{
                .mSource = kDocument,
                .mTarget = world.GetScreen(),
                .mWorld = &world,
                .mOrder = kOrder,
                .mVisible = true,
            } );
            mShown = {};
        }

        auto *document{ service->GetDocument( *mDocument ) };

        if ( !document ) {
            mDocument.reset();
            return;
        }

        if ( screen == mShown || !document->IsLoaded() ) {
            return;
        }

        const auto color{ glm::uvec3{ glm::round( glm::clamp( float3{ screen.mFade }, 0.0f, 1.0f ) * 255.0f ) } };
        document->SetStyle( "fade", "background-color", string::Format( "rgb({}, {}, {})", color.r, color.g, color.b ) );
        document->SetStyle( "fade", "opacity", string::Format( "{:.4f}", screen.mFade.a ) );
        document->SetStyle( "subtitle", "opacity", string::Format( "{:.4f}", screen.mSubtitleOpacity ) );

        if ( screen.mSubtitle != mShown.mSubtitle ) {
            document->SetText( "subtitle", screen.mSubtitle );
        }

        mShown = screen;
    }

    auto SequenceOverlay::Close() -> void {
        if ( auto *service{ mDocument ? ui::RmlUiService::GetPtr() : nullptr } ) {
            service->CloseDocument( *mDocument );
        }

        mDocument.reset();
        mShown = {};
    }

}// namespace mikoto::sequencer
