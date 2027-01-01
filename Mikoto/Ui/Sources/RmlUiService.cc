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

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>

#include <fmt/format.h>

#include <RmlUi/Core.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Debugger.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Graphics/Core/RenderSystem.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Text/LocalizationService.hh>

#include <Ui/MarkdownElement.hh>
#include <Ui/RmlUiService.hh>
#include <Ui/UiDocumentSystem.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    // Faces every document can use. Open Sans is the UI's family; Noto Sans JP fills in the
    // characters it lacks ( Japanese ), as the editor's fonts do.
    struct DefaultFontFace {
        core::cstr mPath{};
        bool mFallback{};
    };

    static constexpr DefaultFontFace kDefaultFontFaces[]{
        { "Resources/Fonts/Open_Sans/static/OpenSans-Regular.ttf", false },
        { "Resources/Fonts/Open_Sans/static/OpenSans-Bold.ttf", false },
        { "Resources/Fonts/Open_Sans/static/OpenSans-Italic.ttf", false },
        { "Resources/Fonts/Open_Sans/static/OpenSans-BoldItalic.ttf", false },
        { "Resources/Fonts/Noto_Sans_JP/static/NotoSansJP-Regular.ttf", true },
    };

    // A wheel notch scrolls this many RmlUi wheel units ( its lines ).
    static constexpr f32 kWheelUnitsPerNotch{ 1.0f };

    // Keys kept between frames when no UI view takes them.
    static constexpr usize kMaxPendingKeys{ 256 };

    // The first gamepad drives document focus as these keys do.
    static constexpr eastl::pair<platform::GamepadButton, Rml::Input::KeyIdentifier> kGamepadNavigation[]{
        { platform::GamepadButton::eDPadUp, Rml::Input::KI_UP },
        { platform::GamepadButton::eDPadDown, Rml::Input::KI_DOWN },
        { platform::GamepadButton::eDPadLeft, Rml::Input::KI_LEFT },
        { platform::GamepadButton::eDPadRight, Rml::Input::KI_RIGHT },
        { platform::GamepadButton::eSouth, Rml::Input::KI_RETURN },
        { platform::GamepadButton::eEast, Rml::Input::KI_ESCAPE },
        { platform::GamepadButton::eRightShoulder, Rml::Input::KI_TAB },
    };

    // The modifiers held now, for pointer input ( key events carry their own ).
    static auto ReadModifiers() -> platform::ModKey {
        const auto *input{ platform::InputSystem::GetPtr() };

        if ( !input ) {
            return platform::ModKey::eNone;
        }

        const auto held{ [input]( const platform::KeyCode left, const platform::KeyCode right ) {
            return input->IsKeyPressed( left ) || input->IsKeyPressed( right );
        } };

        auto modifiers{ platform::ModKey::eNone };

        if ( held( platform::Key_Left_Shift, platform::Key_Right_Shift ) ) {
            modifiers = modifiers | platform::ModKey::eShift;
        }

        if ( held( platform::Key_Left_Control, platform::Key_Right_Control ) ) {
            modifiers = modifiers | platform::ModKey::eControl;
        }

        if ( held( platform::Key_Left_Alt, platform::Key_Right_Alt ) ) {
            modifiers = modifiers | platform::ModKey::eAlt;
        }

        if ( held( platform::Key_Left_Super, platform::Key_Right_Super ) ) {
            modifiers = modifiers | platform::ModKey::eSuper;
        }

        return modifiers;
    }

    // A code point as UTF-8: 1 to 4 bytes, the leading byte marking the length.
    static auto AppendUtf8( eastl::string &text, const u32 codePoint ) -> void {
        constexpr u32 kOneByteMax{ 0x7F };
        constexpr u32 kTwoBytesMax{ 0x7FF };
        constexpr u32 kThreeBytesMax{ 0xFFFF };
        constexpr u32 kCodePointMax{ 0x10FFFF };
        constexpr u32 kContinuation{ 0x80 };
        constexpr u32 kContinuationBits{ 0x3F };

        const auto push{ [&text]( const u32 byte ) {
            text.push_back( static_cast<char>( byte ) );
        } };

        if ( codePoint <= kOneByteMax ) {
            push( codePoint );
        }
        else if ( codePoint <= kTwoBytesMax ) {
            push( 0xC0 | ( codePoint >> 6 ) );
            push( kContinuation | ( codePoint & kContinuationBits ) );
        }
        else if ( codePoint <= kThreeBytesMax ) {
            push( 0xE0 | ( codePoint >> 12 ) );
            push( kContinuation | ( ( codePoint >> 6 ) & kContinuationBits ) );
            push( kContinuation | ( codePoint & kContinuationBits ) );
        }
        else if ( codePoint <= kCodePointMax ) {
            push( 0xF0 | ( codePoint >> 18 ) );
            push( kContinuation | ( ( codePoint >> 12 ) & kContinuationBits ) );
            push( kContinuation | ( ( codePoint >> 6 ) & kContinuationBits ) );
            push( kContinuation | ( codePoint & kContinuationBits ) );
        }
    }

    static auto ToRml( const eastl::string_view text ) -> Rml::String {
        return Rml::String{ text.data(), text.size() };
    }

    static auto ContextName( const UiTargetId target ) -> Rml::String {
        return fmt::format( "mikoto_ui_{}", target );
    }

    static auto ToRmlModifiers( const platform::ModKey modifiers ) -> int {
        const auto has{ [modifiers]( const platform::ModKey key ) {
            return ( modifiers & key ) != platform::ModKey::eNone;
        } };

        auto state{ 0 };
        state |= has( platform::ModKey::eControl ) ? Rml::Input::KM_CTRL : 0;
        state |= has( platform::ModKey::eShift ) ? Rml::Input::KM_SHIFT : 0;
        state |= has( platform::ModKey::eAlt ) ? Rml::Input::KM_ALT : 0;
        state |= has( platform::ModKey::eSuper ) ? Rml::Input::KM_META : 0;
        state |= has( platform::ModKey::eCapsLock ) ? Rml::Input::KM_CAPSLOCK : 0;
        state |= has( platform::ModKey::eNumLock ) ? Rml::Input::KM_NUMLOCK : 0;
        return state;
    }

    // Letters, digits, keypad digits and function keys are runs in both tables; the rest map one by one.
    static auto ToRmlKey( const platform::KeyCode key ) -> Rml::Input::KeyIdentifier {
        using namespace platform;
        using Rml::Input::KeyIdentifier;

        const auto offset{ []( const KeyCode code, const KeyCode first, const KeyIdentifier base ) {
            return static_cast<KeyIdentifier>( base + ( code - first ) );
        } };

        if ( key >= Key_A && key <= Key_Z ) {
            return offset( key, Key_A, Rml::Input::KI_A );
        }

        if ( key >= Key_0 && key <= Key_9 ) {
            return offset( key, Key_0, Rml::Input::KI_0 );
        }

        if ( key >= Key_KP_0 && key <= Key_KP_9 ) {
            return offset( key, Key_KP_0, Rml::Input::KI_NUMPAD0 );
        }

        if ( key >= Key_F1 && key <= Key_F24 ) {
            return offset( key, Key_F1, Rml::Input::KI_F1 );
        }

        switch ( key ) {
            case Key_Space: return Rml::Input::KI_SPACE;
            case Key_Apostrophe: return Rml::Input::KI_OEM_7;
            case Key_Comma: return Rml::Input::KI_OEM_COMMA;
            case Key_Minus: return Rml::Input::KI_OEM_MINUS;
            case Key_Period: return Rml::Input::KI_OEM_PERIOD;
            case Key_Slash: return Rml::Input::KI_OEM_2;
            case Key_Semicolon: return Rml::Input::KI_OEM_1;
            case Key_Equal: return Rml::Input::KI_OEM_PLUS;
            case Key_Left_Bracket: return Rml::Input::KI_OEM_4;
            case Key_Backslash: return Rml::Input::KI_OEM_5;
            case Key_Right_Bracket: return Rml::Input::KI_OEM_6;
            case Key_Grave_Accent: return Rml::Input::KI_OEM_3;
            case Key_World_1: return Rml::Input::KI_OEM_102;
            case Key_Escape: return Rml::Input::KI_ESCAPE;
            case Key_Enter: return Rml::Input::KI_RETURN;
            case Key_Tab: return Rml::Input::KI_TAB;
            case Key_Backspace: return Rml::Input::KI_BACK;
            case Key_Insert: return Rml::Input::KI_INSERT;
            case Key_Delete: return Rml::Input::KI_DELETE;
            case Key_Right: return Rml::Input::KI_RIGHT;
            case Key_Left: return Rml::Input::KI_LEFT;
            case Key_Down: return Rml::Input::KI_DOWN;
            case Key_Up: return Rml::Input::KI_UP;
            case Key_Page_Up: return Rml::Input::KI_PRIOR;
            case Key_Page_Down: return Rml::Input::KI_NEXT;
            case Key_Home: return Rml::Input::KI_HOME;
            case Key_End: return Rml::Input::KI_END;
            case Key_Caps_Lock: return Rml::Input::KI_CAPITAL;
            case Key_Scroll_Lock: return Rml::Input::KI_SCROLL;
            case Key_Num_Lock: return Rml::Input::KI_NUMLOCK;
            case Key_Print_Screen: return Rml::Input::KI_SNAPSHOT;
            case Key_Pause: return Rml::Input::KI_PAUSE;
            case Key_KP_Decimal: return Rml::Input::KI_DECIMAL;
            case Key_KP_Divide: return Rml::Input::KI_DIVIDE;
            case Key_KP_Multiply: return Rml::Input::KI_MULTIPLY;
            case Key_KP_Subtract: return Rml::Input::KI_SUBTRACT;
            case Key_KP_Add: return Rml::Input::KI_ADD;
            case Key_KP_Enter: return Rml::Input::KI_NUMPADENTER;
            case Key_KP_Equal: return Rml::Input::KI_OEM_NEC_EQUAL;
            case Key_Left_Shift: return Rml::Input::KI_LSHIFT;
            case Key_Left_Control: return Rml::Input::KI_LCONTROL;
            case Key_Left_Alt: return Rml::Input::KI_LMENU;
            case Key_Left_Super: return Rml::Input::KI_LMETA;
            case Key_Right_Shift: return Rml::Input::KI_RSHIFT;
            case Key_Right_Control: return Rml::Input::KI_RCONTROL;
            case Key_Right_Alt: return Rml::Input::KI_RMENU;
            case Key_Right_Super: return Rml::Input::KI_RMETA;
            case Key_Menu: return Rml::Input::KI_APPS;
            default: return Rml::Input::KI_UNKNOWN;
        }
    }

    // A document's data model, declared in its head and taken out before RmlUi reads it:
    //
    //   <data-model name="hud">
    //       <var name="health" value="100"/>
    //       <list name="items"/>
    //   </data-model>
    //
    // Elements bind with data-model="hud", as in RmlUi. Each document's model gets a name of its
    // own, so two documents may both call theirs "hud".
    struct PreparedDocument {
        Rml::String mRml{};
        eastl::string mModel{};
        Rml::String mModelName{};// unique in the context
        eastl::vector<eastl::pair<eastl::string, eastl::string>> mVariables{};// name, initial text
        eastl::vector<eastl::string> mLists{};
        eastl::vector<eastl::string> mEvents{};
    };

    static auto PrepareDocument( Rml::String rml, const u64 uniqueId ) -> PreparedDocument {
        MKT_BEGIN_PROFILER();

        static const std::regex kModelBlock{ R"re(<data-model\s+name\s*=\s*"([^"]+)"\s*>([\s\S]*?)</data-model\s*>)re" };
        static const std::regex kVariable{ R"re(<var\s+name\s*=\s*"([^"]+)"(?:\s+value\s*=\s*"([^"]*)")?\s*/?>)re" };
        static const std::regex kList{ R"re(<list\s+name\s*=\s*"([^"]+)"\s*/?>)re" };
        static const std::regex kEvent{ R"re(data-event-[\w-]+\s*=\s*"\s*([A-Za-z_]\w*)\s*\()re" };

        PreparedDocument prepared{};
        std::smatch match{};

        if ( !std::regex_search( rml, match, kModelBlock ) ) {
            prepared.mRml = eastl::move( rml );
            return prepared;
        }

        prepared.mModel = eastl::string{ match[1].str().c_str() };
        prepared.mModelName = fmt::format( "{}__{}", match[1].str(), uniqueId );

        const auto declarations{ match[2].str() };

        for ( auto it{ std::sregex_iterator{ declarations.begin(), declarations.end(), kVariable } }; it != std::sregex_iterator{}; ++it ) {
            prepared.mVariables.emplace_back( eastl::string{ ( *it )[1].str().c_str() }, eastl::string{ ( *it )[2].str().c_str() } );
        }

        for ( auto it{ std::sregex_iterator{ declarations.begin(), declarations.end(), kList } }; it != std::sregex_iterator{}; ++it ) {
            prepared.mLists.emplace_back( ( *it )[1].str().c_str() );
        }

        rml = match.prefix().str() + match.suffix().str();

        for ( auto it{ std::sregex_iterator{ rml.begin(), rml.end(), kEvent } }; it != std::sregex_iterator{}; ++it ) {
            eastl::string name{ ( *it )[1].str().c_str() };

            if ( eastl::find( prepared.mEvents.begin(), prepared.mEvents.end(), name ) == prepared.mEvents.end() ) {
                prepared.mEvents.push_back( eastl::move( name ) );
            }
        }

        // Point the document's data-model attributes at its own model.
        const std::regex attribute{ fmt::format( R"(data-model\s*=\s*"{}")", match[1].str() ) };
        prepared.mRml = std::regex_replace( rml, attribute, fmt::format( R"(data-model="{}")", prepared.mModelName ) );

        return prepared;
    }

    // A declared initial value: a number or a boolean when it reads as one, otherwise text.
    static auto ParseInitialValue( const eastl::string &text ) -> Rml::Variant {
        if ( text == "true" || text == "false" ) {
            return Rml::Variant{ text == "true" };
        }

        if ( !text.empty() ) {
            char *end{};
            const auto number{ std::strtod( text.c_str(), &end ) };

            if ( end == text.c_str() + text.size() ) {
                return Rml::Variant{ number };
            }
        }

        return Rml::Variant{ Rml::String{ text.c_str() } };
    }

    // How often hot reload looks at the documents' files.
    static constexpr std::chrono::milliseconds kHotReloadInterval{ 500 };

    // The newest write among a document and the style sheets beside it ( .rcss ): editing either
    // reloads the document.
    static auto LatestWriteTime( const Rml::String &path ) -> std::filesystem::file_time_type {
        std::error_code error{};
        const std::filesystem::path file{ RmlFileInterface::Resolve( path ) };
        auto latest{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return {};
        }

        for ( const auto &entry: std::filesystem::directory_iterator{ file.parent_path(), error } ) {
            if ( entry.path().extension() == ".rcss" ) {
                latest = eastl::max( latest, entry.last_write_time( error ) );
            }
        }

        return latest;
    }

    // Where a script's document "is", for its relative links: a file name in Assets/UI.
    static auto ScriptDocumentUrl() -> Rml::String {
        constexpr core::cstr kScriptDocument{ "UI/ScriptDocument.rml" };
        const auto path{ ( scripting::ProjectScripts::GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / kScriptDocument ).generic_string() };
        return Rml::String{ path.c_str() };
    }

    // A document's address for RmlUi, which reads "F:" as the start of a protocol ( as in file:// ):
    // a drive's colon is written as '|', and RmlUi turns it back when it opens the links.
    static auto ToDocumentUrl( const Rml::String &path ) -> Rml::String {
        return Rml::StringUtilities::Replace( Rml::StringUtilities::Replace( path, '\\', '/' ), ':', '|' );
    }

    static auto ReadText( const Rml::String &path ) -> eastl::optional<Rml::String> {
        std::ifstream file{ RmlFileInterface::Resolve( path ), std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        std::ostringstream contents{};
        contents << file.rdbuf();
        return contents.str();
    }

    auto RmlUiService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        MKT_CORE_LOGGER_INFO( "Initializing RmlUiService..." );

        mRenderInterface = eastl::make_unique<RmlRenderInterface>( graphics::RenderSystem::Get()->GetGpuDevice() );
        mSystemInterface = eastl::make_unique<RmlSystemInterface>();
        mFileInterface = eastl::make_unique<RmlFileInterface>();

        Rml::SetRenderInterface( mRenderInterface.get() );
        Rml::SetSystemInterface( mSystemInterface.get() );
        Rml::SetFileInterface( mFileInterface.get() );

        if ( !Rml::Initialise() ) {
            MKT_THROW_RUNTIME_ERROR( "RmlUi could not be initialized." );
        }

        MarkdownElement::Register();

        for ( const auto &face: kDefaultFontFaces ) {
            if ( !Rml::LoadFontFace( face.mPath, face.mFallback ) ) {
                MKT_CORE_LOGGER_WARN( "UI: could not load the font '{}'.", face.mPath );
            }
        }

        UiDocumentSystem::Register();
        mIsInitialized = true;
    }

    auto RmlUiService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down RmlUiService..." );

        // Frames in flight still read the textures released here.
        graphics::RenderSystem::Get()->GetGpuDevice()->WaitIdle();

        UiDocumentSystem::Unregister();

        for ( auto &[id, document]: mDocuments ) {
            UnloadDocument( *document );
        }

        mDocuments.clear();

        for ( const auto &[id, target]: mTargets ) {
            Rml::RemoveContext( ContextName( id ) );
        }

        mTargets.clear();

        Rml::Shutdown();
        mRenderInterface->Clear();

        mFontLanguage = {};
        mHasLanguageFont = false;
        mDebuggerReady = false;
        mIsInitialized = false;
    }

    auto RmlUiService::GetTarget( const UiTargetId id ) -> Target & {
        auto &target{ mTargets[id] };

        if ( !target.mContext ) {
            const auto size{ glm::max( target.mSize, uint2{ 1 } ) };
            target.mContext = Rml::CreateContext( ContextName( id ), Rml::Vector2i{ static_cast<int>( size.x ), static_cast<int>( size.y ) } );
        }

        return target;
    }

    auto RmlUiService::FindTarget( const UiTargetId id ) const -> const Target * {
        const auto found{ mTargets.find( id ) };
        return found != mTargets.end() ? &found->second : nullptr;
    }

    auto RmlUiService::SetTargetSize( const UiTargetId id, const uint2 size, const f32 heightInDp ) -> void {
        auto &target{ GetTarget( id ) };

        if ( target.mSize == size && target.mHeightInDp == heightInDp ) {
            return;
        }

        target.mSize = size;
        target.mHeightInDp = heightInDp;

        if ( !target.mContext || size.x == 0 || size.y == 0 ) {
            return;
        }

        target.mContext->SetDimensions( Rml::Vector2i{ static_cast<int>( size.x ), static_cast<int>( size.y ) } );
        target.mContext->SetDensityIndependentPixelRatio( static_cast<f32>( size.y ) / heightInDp );
    }

    auto RmlUiService::IsShownOn( const UiDocument &document, const Target &target ) const -> bool {
        const auto *world{ document.GetDescription().mWorld };
        return !world || !target.mWorld || world == target.mWorld;
    }

    auto RmlUiService::SetTargetWorld( const UiTargetId id, const scene::World *world ) -> void {
        auto &target{ GetTarget( id ) };

        if ( target.mWorld == world ) {
            return;
        }

        target.mWorld = world;

        for ( auto &[documentId, document]: mDocuments ) {
            if ( document->GetDescription().mTarget == id ) {
                document->ApplyVisibility( IsShownOn( *document, target ) );
            }
        }
    }

    auto RmlUiService::RemoveTarget( const UiTargetId id ) -> void {
        if ( !mTargets.contains( id ) ) {
            return;
        }

        eastl::vector<UiDocumentId> closing{};

        for ( const auto &[documentId, document]: mDocuments ) {
            if ( document->GetDescription().mTarget == id ) {
                closing.push_back( documentId );
            }
        }

        for ( const auto documentId: closing ) {
            CloseDocument( documentId );
        }

        Rml::RemoveContext( ContextName( id ) );
        mTargets.erase( id );
    }

    auto RmlUiService::RemoveWorld( const scene::World *world ) -> void {
        CloseDocuments( world );

        eastl::vector<UiTargetId> panels{};

        for ( const auto &[id, target]: mTargets ) {
            if ( ( id & kUiPanelTargetBit ) != 0 && target.mWorld == world ) {
                panels.push_back( id );
            }
        }

        for ( const auto id: panels ) {
            RemoveTarget( id );
        }

        // The screen keeps no pointer to a world that is gone.
        for ( auto &[id, target]: mTargets ) {
            if ( target.mWorld == world ) {
                target.mWorld = nullptr;
            }
        }
    }

    auto RmlUiService::FeedInput( const UiTargetId id, const UiInputFrame &input ) -> void {
        MKT_BEGIN_PROFILER();

        auto &target{ GetTarget( id ) };
        auto *context{ target.mContext };

        if ( !context || target.mSize.x == 0 || target.mSize.y == 0 ) {
            return;
        }

        const auto modifiers{ ToRmlModifiers( ReadModifiers() ) };

        if ( input.mInside ) {
            const auto pixel{ input.mPointer * float2{ target.mSize } };
            context->ProcessMouseMove( static_cast<int>( pixel.x ), static_cast<int>( pixel.y ), modifiers );
        }
        else if ( target.mPointerInside ) {
            context->ProcessMouseLeave();
        }

        target.mPointerInside = input.mInside;

        // Presses start over the image; releases always land, so a drag let go outside ends.
        for ( u32 button{}; button < kUiMouseButtons; ++button ) {
            const auto down{ input.mButtonsDown[button] };

            if ( down && !target.mButtonsDown[button] && input.mInside ) {
                context->ProcessMouseButtonDown( static_cast<int>( button ), modifiers );
                target.mButtonsDown[button] = true;
            }
            else if ( down && !target.mButtonsDown[button] && button == 0 && WantsKeyboard( id ) ) {
                context->GetFocusElement()->Blur();
            }
            else if ( !down && target.mButtonsDown[button] ) {
                context->ProcessMouseButtonUp( static_cast<int>( button ), modifiers );
                target.mButtonsDown[button] = false;
            }
        }

        // RmlUi scrolls down for positive values; a notch away from the user scrolls up.
        if ( input.mInside && input.mWheel != 0.0f ) {
            context->ProcessMouseWheel( Rml::Vector2f{ 0.0f, -input.mWheel * kWheelUnitsPerNotch }, modifiers );
        }

        if ( input.mKeyboard ) {
            FeedKeyboard( *context );
        }
    }

    auto RmlUiService::FeedKeys( const UiTargetId id ) -> void {
        auto &target{ GetTarget( id ) };

        if ( target.mContext ) {
            FeedKeyboard( *target.mContext );
        }
    }

    auto RmlUiService::QueueEvent( const platform::Event &event ) -> void {
        // Bounded: nobody may take them for a while ( no UI shown ).
        if ( mPendingKeys.size() >= kMaxPendingKeys ) {
            return;
        }

        switch ( event.GetType() ) {
            case platform::EventType::KEY_PRESSED_EVENT:
                if ( const auto *pressed{ dynamic_cast<const platform::KeyPressedEvent *>( &event ) } ) {
                    mPendingKeys.push_back( UiKeyStroke{ .mKey = pressed->GetKeyCode(), .mModifiers = pressed->GetModifiers(), .mDown = true } );
                    ++mFreshKeys;
                }
                break;

            case platform::EventType::KEY_RELEASED_EVENT:
                if ( const auto *released{ dynamic_cast<const platform::KeyReleasedEvent *>( &event ) } ) {
                    mPendingKeys.push_back( UiKeyStroke{ .mKey = released->GetKeyCode(), .mModifiers = ReadModifiers(), .mDown = false } );
                    ++mFreshKeys;
                }
                break;

            case platform::EventType::KEY_CHAR_EVENT:
                if ( const auto *typed{ dynamic_cast<const platform::KeyCharEvent *>( &event ) } ) {
                    AppendUtf8( mPendingText, typed->GetChar() );
                }
                break;

            default:
                break;
        }
    }

    // The queued keys and text, then the first gamepad as arrow, enter and escape presses, so
    // documents navigate with RmlUi's own focus rules ( tab order and the nav property ).
    auto RmlUiService::FeedKeyboard( Rml::Context &context ) -> void {
        for ( const auto &stroke: mPendingKeys ) {
            const auto key{ ToRmlKey( stroke.mKey ) };

            if ( key == Rml::Input::KI_UNKNOWN ) {
                continue;
            }

            if ( stroke.mDown ) {
                context.ProcessKeyDown( key, ToRmlModifiers( stroke.mModifiers ) );
            }
            else {
                context.ProcessKeyUp( key, ToRmlModifiers( stroke.mModifiers ) );
            }
        }

        if ( !mPendingText.empty() ) {
            context.ProcessTextInput( ToRml( mPendingText ) );
        }

        mPendingKeys.clear();
        mPendingText.clear();
        mFreshKeys = 0;
        mFreshTextStart = 0;

        const auto *input{ platform::InputSystem::GetPtr() };
        const auto gamepad{ input ? input->GetGamepadID( 0 ) : eastl::nullopt };

        if ( !gamepad ) {
            return;
        }

        for ( const auto &[button, key]: kGamepadNavigation ) {
            if ( input->WasGamepadButtonPressedThisFrame( *gamepad, button ) ) {
                context.ProcessKeyDown( key, 0 );
            }

            if ( input->WasGamepadButtonReleasedThisFrame( *gamepad, button ) ) {
                context.ProcessKeyUp( key, 0 );
            }
        }
    }

    auto RmlUiService::WantsPointer( const UiTargetId id ) const -> bool {
        const auto *target{ FindTarget( id ) };

        if ( !target || !target->mContext ) {
            return false;
        }

        // A document's body fills its target: only something on it takes the pointer. Elements
        // with pointer-events: none leave the hover on the context's root, which is no document's.
        const auto *hover{ target->mContext->GetHoverElement() };
        const auto *document{ hover ? hover->GetOwnerDocument() : nullptr };
        return document && hover != document;
    }

    auto RmlUiService::WantsKeyboard( const UiTargetId id ) const -> bool {
        const auto *target{ FindTarget( id ) };

        if ( !target || !target->mContext ) {
            return false;
        }

        const auto *focus{ target->mContext->GetFocusElement() };

        if ( !focus ) {
            return false;
        }

        const auto &tag{ focus->GetTagName() };

        if ( tag == "textarea" ) {
            return true;
        }

        if ( tag != "input" ) {
            return false;
        }

        const auto type{ focus->GetAttribute<Rml::String>( "type", "text" ) };
        return type == "text" || type == "password";
    }

    auto RmlUiService::LoadLanguageFont() -> void {
        const auto language{ text::GetCurrentLanguageCode() };

        if ( language == mFontLanguage ) {
            return;
        }

        mFontLanguage = language;

        const auto path{ text::FindSystemFont() };

        if ( mHasLanguageFont || path.IsEmpty() ) {
            return;
        }

        mHasLanguageFont = Rml::LoadFontFace( path.GetC_Str(), true );

        if ( !mHasLanguageFont ) {
            MKT_CORE_LOGGER_WARN( "UI: could not load the font '{}'.", path.GetC_Str() );
        }
    }

    auto RmlUiService::UpdateInterfaces() -> void {
        MKT_BEGIN_PROFILER();

        const auto frameIndex{ graphics::RenderSystem::Get()->GetFrameIndex() };

        if ( frameIndex == mUpdatedFrame ) {
            return;
        }

        mUpdatedFrame = frameIndex;
        mRenderInterface->CollectReleased( frameIndex );
        LoadLanguageFont();

        if ( mHotReload ) {
            ReloadChangedDocuments();
        }

        // Scripts read this frame's events during the world update, which is over: start afresh.
        for ( auto &[id, document]: mDocuments ) {
            document->ClearEvents();
            document->GetModel().Flush();
        }

        for ( auto &[id, target]: mTargets ) {
            if ( !target.mContext ) {
                continue;
            }

            // Styles and pictures are read when they are needed first.
            eastl::vector<eastl::string> problems{};
            mSystemInterface->Record( &problems );
            target.mContext->Update();

            if ( target.mSize.x == 0 || target.mSize.y == 0 ) {
                target.mDrawList.Clear();
                mSystemInterface->Record( nullptr );
                AddProblems( id, problems );
                continue;
            }

            mRenderInterface->BeginTarget( target.mDrawList, target.mSize );
            target.mContext->Render();
            mRenderInterface->EndTarget();
            mSystemInterface->Record( nullptr );
            AddProblems( id, problems );
        }

        // Closed documents are gone after their context's update: their models can go too.
        for ( const auto &[context, model]: mClosedModels ) {
            if ( auto *rmlContext{ Rml::GetContext( context ) } ) {
                rmlContext->RemoveDataModel( model );
            }
        }

        mClosedModels.clear();

        // Input nobody took by the update before this one ( no focused UI view ) is stale.
        mPendingKeys.erase( mPendingKeys.begin(), mPendingKeys.end() - static_cast<std::ptrdiff_t>( mFreshKeys ) );
        mPendingText.erase( 0, mFreshTextStart );
        mFreshKeys = 0;
        mFreshTextStart = mPendingText.size();
    }

    // A document's file, or a style sheet it links, saved since it was read: read it again.
    // Polled, as files are few; style sheets count through the document's folder time.
    auto RmlUiService::ReloadChangedDocuments() -> void {
        const auto now{ std::chrono::steady_clock::now() };

        if ( now - mLastReloadCheck < kHotReloadInterval ) {
            return;
        }

        mLastReloadCheck = now;

        eastl::vector<UiDocumentId> changed{};

        for ( const auto &[id, document]: mDocuments ) {
            const auto &description{ document->GetDescription() };

            if ( description.mPath.empty() || !description.mSource.empty() ) {
                continue;
            }

            if ( LatestWriteTime( ToRml( description.mPath ) ) != document->mWriteTime ) {
                changed.push_back( id );
            }
        }

        // ReloadDocument forgets RmlUi's parsed style sheets and templates, or edits would not show.
        for ( const auto id: changed ) {
            ReloadDocument( id );
        }
    }

    auto RmlUiService::AddProblems( const UiTargetId id, const eastl::vector<eastl::string> &problems ) -> void {
        if ( problems.empty() ) {
            return;
        }

        for ( auto &[documentId, document]: mDocuments ) {
            if ( document->GetDescription().mTarget != id ) {
                continue;
            }

            for ( const auto &problem: problems ) {
                if ( eastl::find( document->mProblems.begin(), document->mProblems.end(), problem ) == document->mProblems.end() ) {
                    document->mProblems.push_back( problem );
                }
            }
        }
    }

    auto RmlUiService::GetDrawList( const UiTargetId id ) const -> const UiDrawList * {
        const auto *target{ FindTarget( id ) };
        return target && !target->mDrawList.mCommands.empty() ? &target->mDrawList : nullptr;
    }

    auto RmlUiService::LoadDocument( UiDocument &document ) -> void {
        MKT_BEGIN_PROFILER();

        auto &target{ GetTarget( document.mDescription.mTarget ) };

        if ( !target.mContext ) {
            return;
        }

        document.mProblems.clear();

        const auto &description{ document.mDescription };
        // Relative links resolve from the document's file; a document built by a script has
        // none, so its links resolve from Assets/UI, where the editor bakes such documents.
        const auto sourceUrl{ description.mPath.empty() ? ScriptDocumentUrl() : RmlFileInterface::Resolve( ToRml( description.mPath ) ) };

        Rml::String rml{};

        if ( !description.mSource.empty() ) {
            rml = ToRml( description.mSource );
        }
        else if ( auto text{ ReadText( ToRml( description.mPath ) ) } ) {
            rml = eastl::move( *text );
        }
        else {
            document.mProblems.push_back( string::Format( "Could not read '{}'.", sourceUrl ) );
            MKT_CORE_LOGGER_ERROR( "UI: could not read the document '{}' ( {} ).", description.mPath.c_str(), sourceUrl );
            return;
        }

        auto prepared{ PrepareDocument( eastl::move( rml ), ++mModelGeneration ) };

        if ( !prepared.mModelName.empty() ) {
            auto &model{ document.mModel };
            model.SetName( prepared.mModel );

            // A reload keeps what scripts set; declared values only fill what is new.
            eastl::vector<eastl::string> variables{};

            for ( const auto &[name, initial]: prepared.mVariables ) {
                if ( !model.GetValue( name ) ) {
                    model.SetValue( name, ParseInitialValue( initial ) );
                }

                variables.push_back( name );
            }

            model.Bind( target.mContext->CreateDataModel( prepared.mModelName ), variables, prepared.mLists, prepared.mEvents );
            document.mModelName = prepared.mModelName;
        }

        if ( description.mSource.empty() ) {
            document.mWriteTime = LatestWriteTime( ToRml( description.mPath ) );
        }

        mSystemInterface->Record( &document.mProblems );
        auto *loaded{ target.mContext->LoadDocumentFromMemory( prepared.mRml, ToDocumentUrl( sourceUrl ) ) };
        mSystemInterface->Record( nullptr );

        if ( !loaded ) {
            MKT_CORE_LOGGER_ERROR( "UI: the document '{}' has errors; see the RmlUi messages.", description.mPath.c_str() );
            UnloadDocument( document );
            return;
        }

        document.Attach( loaded );
        document.ApplyVisibility( IsShownOn( document, target ) );
    }

    auto RmlUiService::UnloadDocument( UiDocument &document ) -> void {
        auto *loaded{ document.mDocument };
        document.Detach();
        document.mModel.Unbind();

        if ( loaded ) {
            loaded->Close();
        }

        if ( !document.mModelName.empty() ) {
            if ( const auto *target{ FindTarget( document.mDescription.mTarget ) }; target && target->mContext ) {
                mClosedModels.emplace_back( target->mContext->GetName(), document.mModelName );
            }

            document.mModelName.clear();
        }
    }

    auto RmlUiService::OpenDocument( UiDocumentDescription description ) -> UiDocumentId {
        MKT_BEGIN_PROFILER();

        const auto id{ mNextDocument++ };
        auto &document{ *mDocuments.emplace( id, eastl::make_unique<UiDocument>( id, eastl::move( description ) ) ).first->second };

        LoadDocument( document );
        return id;
    }

    auto RmlUiService::CloseDocument( const UiDocumentId id ) -> void {
        const auto found{ mDocuments.find( id ) };

        if ( found == mDocuments.end() ) {
            return;
        }

        UnloadDocument( *found->second );
        mDocuments.erase( found );
    }

    auto RmlUiService::CloseDocuments( const scene::World *world ) -> void {
        eastl::vector<UiDocumentId> closing{};

        for ( const auto &[id, document]: mDocuments ) {
            if ( document->GetDescription().mWorld == world ) {
                closing.push_back( id );
            }
        }

        for ( const auto id: closing ) {
            CloseDocument( id );
        }
    }

    auto RmlUiService::ForgetStyleSheets() -> void {
        Rml::Factory::ClearStyleSheetCache();
        Rml::Factory::ClearTemplateCache();
    }

    auto RmlUiService::ReloadDocument( const UiDocumentId id ) -> void {
        if ( auto *document{ GetDocument( id ) } ) {
            ForgetStyleSheets();

            UnloadDocument( *document );
            LoadDocument( *document );
        }
    }

    auto RmlUiService::ReloadDocuments( const eastl::string_view path ) -> void {
        ForgetStyleSheets();

        for ( auto &[id, document]: mDocuments ) {
            if ( eastl::string_view{ document->GetDescription().mPath } == path && document->GetDescription().mSource.empty() ) {
                UnloadDocument( *document );
                LoadDocument( *document );
            }
        }
    }

    auto RmlUiService::SetDocumentSource( const UiDocumentId id, eastl::string source ) -> void {
        if ( auto *document{ GetDocument( id ) } ) {
            document->mDescription.mSource = eastl::move( source );
            UnloadDocument( *document );
            LoadDocument( *document );
        }
    }

    auto RmlUiService::GetDocument( const UiDocumentId id ) -> UiDocument * {
        const auto found{ mDocuments.find( id ) };
        return found != mDocuments.end() ? found->second.get() : nullptr;
    }

    auto RmlUiService::FindDocument( const scene::World *world, const u64 owner ) -> UiDocument * {
        for ( auto &[id, document]: mDocuments ) {
            const auto &description{ document->GetDescription() };

            if ( description.mWorld == world && description.mOwner == owner ) {
                return document.get();
            }
        }

        return nullptr;
    }

    auto RmlUiService::SetDebuggerVisible( const bool visible ) -> void {
        mDebuggerVisible = visible;

        if ( visible && !mDebuggerReady ) {
            const auto &target{ GetTarget( kScreenTarget ) };
            mDebuggerReady = target.mContext && Rml::Debugger::Initialise( target.mContext );
        }

        if ( mDebuggerReady ) {
            Rml::Debugger::SetVisible( visible );
        }
    }

}// namespace mikoto::ui
