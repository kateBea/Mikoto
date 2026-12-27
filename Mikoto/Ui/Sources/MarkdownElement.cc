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


#include <fstream>
#include <iterator>
#include <string>

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/SystemInterface.h>

#include <Core/Profiler.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Ui/Markdown.hh>
#include <Ui/MarkdownElement.hh>
#include <Ui/RmlInterfaces.hh>

namespace mikoto::ui {

    // How often it looks whether the file changed.
    static constexpr std::chrono::milliseconds kLookInterval{ 500 };

    static constexpr const char *kShownClass{ "shown" };

    MarkdownElement::MarkdownElement( const Rml::String &tag )
        : Element{ tag } {
    }

    auto MarkdownElement::Register() -> void {
        // RmlUi keeps the address, so it lives as long as the program.
        static Rml::ElementInstancerGeneric<MarkdownElement> instancer{};
        Rml::Factory::RegisterElementInstancer( "markdown", &instancer );
    }

    auto MarkdownElement::OnAttributeChange( const Rml::ElementAttributes &attributes ) -> void {
        Element::OnAttributeChange( attributes );
        mIsStale |= attributes.find( "src" ) != attributes.end();
    }

    auto MarkdownElement::OnUpdate() -> void {
        Element::OnUpdate();

        // The document it stands in, which its path starts from, is known here for the first time.
        if ( mIsStale ) {
            mIsStale = false;
            Load();
            return;
        }

        const auto now{ std::chrono::steady_clock::now() };

        if ( mFile.empty() || now - mLastLook < kLookInterval ) {
            return;
        }

        mLastLook = now;
        std::error_code error{};

        // Another language may have another file.
        if ( const auto time{ std::filesystem::last_write_time( mFile, error ) }; ( !error && time != mWriteTime ) || FindFile() != mFile ) {
            Load();
        }
    }

    auto MarkdownElement::FindFile() const -> std::filesystem::path {
        const auto source{ GetAttribute<Rml::String>( "src", "" ) };

        if ( source.empty() ) {
            return {};
        }

        if ( source.front() == '/' ) {
            const auto path{ scripting::ProjectScripts::Resolve( eastl::string_view{ source.data() + 1, source.size() - 1 } ) };
            return FindTranslation( path.GetPathTyped<std::filesystem::path>() );
        }

        const auto *document{ GetOwnerDocument() };
        Rml::String path{};
        Rml::GetSystemInterface()->JoinPath( path, document ? Rml::StringUtilities::Replace( document->GetSourceURL(), '|', ':' ) : Rml::String{}, source );
        return FindTranslation( std::filesystem::path{ RmlFileInterface::Resolve( path ) } );
    }

    auto MarkdownElement::Load() -> void {
        MKT_BEGIN_PROFILER();

        mFile = FindFile();

        if ( mFile.empty() ) {
            SetInnerRML( "" );
            return;
        }

        std::ifstream file{ mFile, std::ios::binary };

        if ( !file ) {
            MKT_CORE_LOGGER_WARN( "UI: could not read the Markdown file '{}'.", mFile.string() );
            SetInnerRML( "" );
            mFile.clear();
            return;
        }

        std::error_code error{};
        mWriteTime = std::filesystem::last_write_time( mFile, error );
        const std::string text{ std::istreambuf_iterator<char>{ file }, {} };
        const auto rml{ MarkdownToRml( { text.data(), text.size() } ) };
        SetInnerRML( Rml::String{ rml.data(), rml.size() } );
    }

    auto MarkdownElement::ProcessDefaultAction( Rml::Event &event ) -> void {
        Element::ProcessDefaultAction( event );

        if ( event != Rml::EventId::Click ) {
            return;
        }

        auto *link{ event.GetTargetElement() };

        while ( link && link != this && link->GetTagName() != "a" ) {
            link = link->GetParentNode();
        }

        if ( !link || link == this ) {
            return;
        }

        // Only pages of the web, and nobody goes to one unseen.
        const auto address{ link->GetAttribute<Rml::String>( "href", "" ) };

        if ( !address.starts_with( "https://" ) && !address.starts_with( "http://" ) ) {
            return;
        }

        if ( link->IsClassSet( kShownClass ) ) {
            filesystem::OpenInBrowser( { address.data(), address.size() } );
            return;
        }

        link->SetClass( kShownClass, true );
        link->SetInnerRML( link->GetInnerRML() + " <span class=\"address\">" + Rml::StringUtilities::EncodeRml( address ) + "</span>" );
    }
}// namespace mikoto::ui
