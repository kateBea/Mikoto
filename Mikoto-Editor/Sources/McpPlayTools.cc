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


#include <array>
#include <cctype>
#include <memory>

#include <fmt/format.h>

#include <Logging/Logger.hh>

#include <Platform/InputSystem.hh>

#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>

#include <Application/EditorState.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    // Play starts and stops within this time, or the call reports what it saw.
    static constexpr std::chrono::seconds kPlayTimeout{ 60 };
    static constexpr core::i64 kMaxFrames{ 3600 };
    static constexpr core::f32 kMaxTimeScale{ 100.0f };

    struct NamedKey {
        std::string_view mName{};
        platform::KeyCode mKey{};
    };

    // Keys beyond letters and digits, by the names agents use.
    static constexpr std::array kNamedKeys{
        NamedKey{ "space", platform::Key_Space },
        NamedKey{ "enter", static_cast<platform::KeyCode>( MKT_KEY_ENTER ) },
        NamedKey{ "escape", static_cast<platform::KeyCode>( MKT_KEY_ESCAPE ) },
        NamedKey{ "tab", static_cast<platform::KeyCode>( MKT_KEY_TAB ) },
        NamedKey{ "backspace", static_cast<platform::KeyCode>( MKT_KEY_BACKSPACE ) },
        NamedKey{ "left", static_cast<platform::KeyCode>( MKT_KEY_LEFT ) },
        NamedKey{ "right", static_cast<platform::KeyCode>( MKT_KEY_RIGHT ) },
        NamedKey{ "up", static_cast<platform::KeyCode>( MKT_KEY_UP ) },
        NamedKey{ "down", static_cast<platform::KeyCode>( MKT_KEY_DOWN ) },
        NamedKey{ "shift", static_cast<platform::KeyCode>( MKT_KEY_LEFT_SHIFT ) },
        NamedKey{ "control", static_cast<platform::KeyCode>( MKT_KEY_LEFT_CONTROL ) },
        NamedKey{ "alt", static_cast<platform::KeyCode>( MKT_KEY_LEFT_ALT ) },
    };

    // The function keys are consecutive codes from F1.
    static constexpr core::i32 kFunctionKeys{ 12 };

    static auto ParseKey( std::string name, platform::KeyCode& key ) -> bool {
        for ( auto& letter: name ) {
            letter = static_cast<char>( std::tolower( static_cast<unsigned char>( letter ) ) );
        }

        if ( name.size() == 1 && std::isalnum( static_cast<unsigned char>( name[0] ) ) ) {
            // Letter and digit codes are their upper-case ASCII values.
            key = static_cast<platform::KeyCode>( std::toupper( static_cast<unsigned char>( name[0] ) ) );
            return true;
        }

        if ( name.size() >= 2 && name[0] == 'f' ) {
            const auto number{ std::atoi( name.c_str() + 1 ) };

            if ( number >= 1 && number <= kFunctionKeys ) {
                key = static_cast<platform::KeyCode>( MKT_KEY_F1 + number - 1 );
                return true;
            }
        }

        for ( const auto& named: kNamedKeys ) {
            if ( named.mName == name ) {
                key = named.mKey;
                return true;
            }
        }

        return false;
    }

    static auto ParseMouseButton( const std::string& name, platform::MouseButton& button ) -> bool {
        if ( name == "left" || name == "right" || name == "middle" ) {
            button = static_cast<platform::MouseButton>( name == "left" ? MKT_MOUSE_BUTTON_LEFT : name == "right" ? MKT_MOUSE_BUTTON_RIGHT : MKT_MOUSE_BUTTON_MIDDLE );
            return true;
        }

        return false;
    }

    /** What the Play tools share: the time scale a pause keeps, to restore on resume. */
    struct PlayControl {
        eastl::optional<core::f32> mPausedScale{};
    };

    static auto GetPlayingWorld( EditorContext& context, ToolCall& call ) -> scene::World* {
        auto* world{ context.mEditorState ? context.mEditorState->mActiveScene : nullptr };

        if ( !world || !context.mEditorState->mRuntimeActive ) {
            call.Finish( ToolResult::Error( "The editor is not in Play; call play first." ) );
            return nullptr;
        }

        return world;
    }

    static auto RegisterSessionControl( Catalog& catalog, EditorContext& context, const std::shared_ptr<PlayControl>& control ) -> void {
        catalog.Register( Tool{
            .mName = "play",
            .mTitle = "Play",
            .mDescription = "Enters Play, as the Play button does: the scene runs as the game. Edits are refused in Play and anything that happens in it is discarded on stop.",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mHandler = [&context, control]( ToolCall& call ) {
                auto& state{ *context.mEditorState };

                if ( state.mRuntimeActive ) {
                    call.Finish( ToolResult::Text( "Already in Play." ) );
                    return;
                }

                if ( !state.mActiveScene || !state.mCommands.mRequestPlay ) {
                    call.Finish( ToolResult::Error( "No scene is open." ) );
                    return;
                }

                control->mPausedScale.reset();
                state.mCommands.mRequestPlay();

                call.Wait( [&context]( ToolCall& waiting ) {
                    if ( context.mEditorState->mRuntimeActive ) {
                        waiting.Finish( ToolResult::Text( "Playing. read_console shows what the scripts print; screenshot with view game shows the game." ) );
                    }
                    else if ( waiting.GetElapsed() > kPlayTimeout ) {
                        waiting.Finish( ToolResult::Error( "Play did not start; read_console for errors ( scripts that failed to build stop it )." ) );
                    }
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "stop",
            .mTitle = "Stop",
            .mDescription = "Leaves Play; the scene returns to how it was before.",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mHandler = [&context, control]( ToolCall& call ) {
                auto& state{ *context.mEditorState };

                if ( !state.mRuntimeActive ) {
                    call.Finish( ToolResult::Text( "Not in Play." ) );
                    return;
                }

                if ( auto* input{ platform::InputSystem::GetPtr() } ) {
                    input->ClearSyntheticInput();
                }

                control->mPausedScale.reset();
                state.mCommands.mRequestStop();

                call.Wait( [&context]( ToolCall& waiting ) {
                    if ( !context.mEditorState->mRuntimeActive ) {
                        waiting.Finish( ToolResult::Text( "Stopped." ) );
                    }
                    else if ( waiting.GetElapsed() > kPlayTimeout ) {
                        waiting.Finish( ToolResult::Error( "Play did not stop." ) );
                    }
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "pause",
            .mTitle = "Pause or resume",
            .mDescription = "Freezes the game's time in Play, or resumes it. While paused, step_frames advances it.",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .Boolean( "paused", "True to pause, false to resume.", true )
                                .Build(),
            .mHandler = [&context, control]( ToolCall& call ) {
                auto* world{ GetPlayingWorld( context, call ) };

                if ( !world ) {
                    return;
                }

                const bool pause{ call.Get<bool>( "paused", true ) };

                if ( pause && !control->mPausedScale ) {
                    control->mPausedScale = world->GetTimeScale();
                    world->SetTimeScale( 0.0f );
                }
                else if ( !pause && control->mPausedScale ) {
                    world->SetTimeScale( *control->mPausedScale );
                    control->mPausedScale.reset();
                }

                call.Finish( ToolResult::Text( pause ? "Paused." : "Running." ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "step_frames",
            .mTitle = "Step frames",
            .mDescription = "While paused, lets the game run this many frames, then pauses it again.",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .Integer( "frames", "Frames to run ( default 1, at most 3600 ).", false )
                                .Build(),
            .mHandler = [&context, control]( ToolCall& call ) {
                auto* world{ GetPlayingWorld( context, call ) };

                if ( !world ) {
                    return;
                }

                if ( !control->mPausedScale ) {
                    call.Finish( ToolResult::Error( "Pause first: step_frames runs a paused game." ) );
                    return;
                }

                const auto frames{ std::clamp<core::i64>( call.Get<core::i64>( "frames", 1 ), 1, kMaxFrames ) };
                core::i64 done{};
                world->SetTimeScale( *control->mPausedScale );

                // Requests run before the world updates: each poll follows one updated frame.
                call.Wait( [&context, control, frames, done]( ToolCall& waiting ) mutable {
                    auto* scene{ context.mEditorState->mActiveScene };

                    if ( !context.mEditorState->mRuntimeActive || !scene ) {
                        waiting.Finish( ToolResult::Error( "Play stopped while stepping." ) );
                        return;
                    }

                    if ( ++done >= frames ) {
                        scene->SetTimeScale( 0.0f );
                        waiting.Finish( ToolResult::Text( fmt::format( "Ran {} frames; paused.", frames ) ) );
                    }
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "set_time_scale",
            .mTitle = "Set the time scale",
            .mDescription = "How fast the game's time runs in Play ( 1 is normal, 0.25 slow motion ).",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .Number( "scale", "The time scale, 0 to 100.", true )
                                .Build(),
            .mHandler = [&context, control]( ToolCall& call ) {
                auto* world{ GetPlayingWorld( context, call ) };

                if ( !world ) {
                    return;
                }

                const auto scale{ std::clamp( call.Get<core::f32>( "scale", 1.0f ), 0.0f, kMaxTimeScale ) };

                // A paused game keeps the new scale for when it resumes.
                if ( control->mPausedScale ) {
                    control->mPausedScale = scale;
                }
                else {
                    world->SetTimeScale( scale );
                }

                call.Finish( ToolResult::Text( fmt::format( "Time scale {}.", scale ) ) );
            },
        } );
    }

    static auto RegisterInputTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "send_input",
            .mTitle = "Send input",
            .mDescription = "Holds keys, mouse buttons or input actions for some frames in Play, as a player would; scripts and the game UI see them. Actions are the project's ( Horizontal, Jump… ), with values from -1 to 1.",
            .mGroup = "Play",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .Array( "keys", "Keys to hold: letters, digits, space, enter, escape, tab, backspace, arrows ( left, right, up, down ), shift, control, alt, f1 to f12.", { { "type", "string" } } )
                                .Array( "mouse_buttons", "Mouse buttons to hold: left, right, middle.", { { "type", "string" } } )
                                .Object( "actions", "Action values by name ( { \"Horizontal\": 1, \"Jump\": 1 } )." )
                                .Integer( "frames", "How many frames to hold them ( default 1, at most 3600 ).", false )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* input{ platform::InputSystem::GetPtr() };

                if ( !GetPlayingWorld( context, call ) ) {
                    return;
                }

                if ( !input ) {
                    call.Finish( ToolResult::Error( "Input is not running." ) );
                    return;
                }

                eastl::vector<platform::KeyCode> keys{};
                eastl::vector<platform::MouseButton> buttons{};
                eastl::vector<eastl::pair<eastl::string, core::f32>> actions{};

                for ( const auto& name: GetMember<nlohmann::json>( call.GetArguments(), "keys", nlohmann::json::array() ) ) {
                    platform::KeyCode key{};

                    if ( !name.is_string() || !ParseKey( name.get<std::string>(), key ) ) {
                        call.Finish( ToolResult::Error( fmt::format( "Unknown key {}.", name.dump() ) ) );
                        return;
                    }

                    keys.push_back( key );
                }

                for ( const auto& name: GetMember<nlohmann::json>( call.GetArguments(), "mouse_buttons", nlohmann::json::array() ) ) {
                    platform::MouseButton button{};

                    if ( !name.is_string() || !ParseMouseButton( name.get<std::string>(), button ) ) {
                        call.Finish( ToolResult::Error( fmt::format( "Unknown mouse button {}.", name.dump() ) ) );
                        return;
                    }

                    buttons.push_back( button );
                }

                for ( const auto& [name, value]: GetMember<nlohmann::json>( call.GetArguments(), "actions", nlohmann::json::object() ).items() ) {
                    if ( input->GetActionMap().Find( eastl::string_view{ name.data(), name.size() } ) < 0 || !value.is_number() ) {
                        call.Finish( ToolResult::Error( fmt::format( "Unknown action \"{}\", or its value is not a number.", name ) ) );
                        return;
                    }

                    actions.emplace_back( eastl::string{ name.c_str() }, value.get<core::f32>() );
                }

                const auto frames{ std::clamp<core::i64>( call.Get<core::i64>( "frames", 1 ), 1, kMaxFrames ) };
                core::i64 held{};

                // Pressed now, sampled by the input system at the start of the next frame.
                const auto apply{ [input, keys, buttons, actions]( const bool pressed ) {
                    for ( const auto key: keys ) {
                        input->SetSyntheticKey( key, pressed );
                    }

                    for ( const auto button: buttons ) {
                        input->SetSyntheticMouseButton( button, pressed );
                    }

                    for ( const auto& [name, value]: actions ) {
                        input->SetSyntheticAction( name, pressed ? value : 0.0f );
                    }
                } };

                apply( true );

                call.Wait( [&context, apply, frames, held]( ToolCall& waiting ) mutable {
                    // Scripts read input only while the game has focus: the agent gives it.
                    if ( auto* scripting{ scripting::ScriptingService::GetPtr() } ) {
                        scripting->SetInputFocus( true, true );
                    }

                    if ( !context.mEditorState->mRuntimeActive || ++held > frames ) {
                        apply( false );
                        waiting.Finish( ToolResult::Text( fmt::format( "Held for {} frames.", std::min( held, frames ) ) ) );
                    }
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "run_lua",
            .mTitle = "Run Lua",
            .mDescription = "Runs Lua in the open world's script state, with the scripting API ( mikoto://docs/scripting-api ): an expression returns its value, print writes to the result. In the editor it changes the scene without undo. Logged to the console.",
            .mGroup = "Scripting",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .String( "code", "Lua code.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };
                auto* scripting{ scripting::ScriptingService::GetPtr() };

                if ( !world ) {
                    return;
                }

                const auto code{ call.Get<std::string>( "code", {} ) };
                MKT_CORE_LOGGER_INFO( "Assistant: {} runs Lua:\n{}", call.GetClient(), code );

                eastl::string output{};
                const bool succeeded{ scripting && scripting->ExecuteLua( *world, eastl::string_view{ code.data(), code.size() }, output ) };
                auto result{ ToolResult::Text( output.empty() ? ( succeeded ? "Done." : "Scripting is not running." ) : output.c_str() ) };
                result.mIsError = !succeeded;
                call.Finish( std::move( result ) );
            },
            .mRunsCode = true,
        } );
    }

    auto RegisterPlayTools( Catalog& catalog, EditorContext& context ) -> void {
        const auto control{ std::make_shared<PlayControl>() };
        RegisterSessionControl( catalog, context, control );
        RegisterInputTools( catalog, context );
    }
}// namespace mikoto::editor::mcp
