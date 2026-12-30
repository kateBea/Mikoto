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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/PropertiesIteratorView.h>
#include <RmlUi/Core/Property.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Ui/UiInspection.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    static constexpr usize kSides{ 4 };

    // RmlUi keeps only the long names. Their order is that of the short one's values.
    struct Shorthand {
        cstr mName{};
        eastl::array<cstr, kSides> mParts{};
    };

    static constexpr Shorthand kShorthands[]{
        { "margin", { "margin-top", "margin-right", "margin-bottom", "margin-left" } },
        { "padding", { "padding-top", "padding-right", "padding-bottom", "padding-left" } },
        { "border-width", { "border-top-width", "border-right-width", "border-bottom-width", "border-left-width" } },
        { "border-color", { "border-top-color", "border-right-color", "border-bottom-color", "border-left-color" } },
        { "border-radius", { "border-top-left-radius", "border-top-right-radius", "border-bottom-right-radius", "border-bottom-left-radius" } },
    };

    static auto ToEastl( const Rml::String &text ) -> eastl::string {
        return eastl::string{ text.data(), text.size() };
    }

    static auto IsText( const Rml::Element &element ) -> bool {
        return element.GetTagName() == "#text";
    }

    static auto GetName( const Rml::Element &element ) -> eastl::string {
        auto name{ ToEastl( element.GetTagName() ) };

        if ( const auto &id{ element.GetId() }; !id.empty() ) {
            name += "#" + ToEastl( id );
        }

        auto classes{ ToEastl( element.GetClassNames() ) };
        eastl::replace( classes.begin(), classes.end(), ' ', '.' );
        return classes.empty() ? name : name + "." + classes;
    }

    static auto GetTitle( const Rml::Element &element ) -> eastl::string {
        if ( const auto &id{ element.GetId() }; !id.empty() ) {
            return ToEastl( id );
        }

        const auto classes{ ToEastl( element.GetClassNames() ) };
        return classes.empty() ? ToEastl( element.GetTagName() ) : classes.substr( 0, classes.find( ' ' ) );
    }

    static auto GetKind( const Rml::Element &element ) -> eastl::string {
        const auto tag{ ToEastl( element.GetTagName() ) };
        return tag == "input" ? tag + "." + ToEastl( element.GetAttribute<Rml::String>( "type", "text" ) ) : tag;
    }

    static auto CollectFrom( Rml::Element &element, const u32 depth, eastl::string path, eastl::vector<UiElementInfo> &elements ) -> void {
        const auto place{ elements.size() };
        elements.push_back( {
            .mElement = &element,
            .mPath = path,
            .mName = GetName( element ),
            .mTitle = GetTitle( element ),
            .mKind = GetKind( element ),
            .mDepth = depth,
        } );

        for ( int index{}; index < element.GetNumChildren(); ++index ) {
            auto &child{ *element.GetChild( index ) };

            if ( !IsText( child ) ) {
                CollectFrom( child, depth + 1, string::Format( "{}/{}", path, index ), elements );
                continue;
            }

            auto text{ ToEastl( static_cast<Rml::ElementText &>( child ).GetText() ) };
            text.trim();
            auto &whole{ elements[place].mText };
            whole += !whole.empty() && !text.empty() ? " " + text : text;
        }
    }

    auto CollectElements( const UiDocument &document ) -> eastl::vector<UiElementInfo> {
        MKT_BEGIN_PROFILER();
        eastl::vector<UiElementInfo> elements{};

        if ( auto *root{ document.GetRoot() } ) {
            CollectFrom( *root, 0, "0", elements );
        }

        return elements;
    }

    // As many values as it takes: all sides, then top and bottom with left and right.
    static auto JoinSides( const eastl::array<eastl::string, kSides> &values ) -> eastl::string {
        const auto &[top, right, bottom, left]{ values };

        if ( top == right && top == bottom && top == left ) {
            return top;
        }

        return top == bottom && right == left ? top + " " + right : top + " " + right + " " + bottom + " " + left;
    }

    static auto Shorten( UiStyleRule &rule ) -> void {
        auto &properties{ rule.mProperties };

        for ( const auto &shorthand: kShorthands ) {
            const auto find{ [&properties]( const cstr name ) {
                return eastl::find_if( properties.begin(), properties.end(), [name]( const auto &property ) { return property.first == name; } );
            } };

            if ( !eastl::all_of( shorthand.mParts.begin(), shorthand.mParts.end(), [&]( const cstr part ) { return find( part ) != properties.end(); } ) ) {
                continue;
            }

            eastl::array<eastl::string, kSides> values{};

            for ( usize side{}; side < kSides; ++side ) {
                const auto found{ find( shorthand.mParts[side] ) };
                values[side] = eastl::move( found->second );
                properties.erase( found );
            }

            properties.emplace_back( shorthand.mName, JoinSides( values ) );
        }

        eastl::sort( properties.begin(), properties.end() );
    }

    auto CollectStyles( Rml::Element &element ) -> eastl::vector<UiStyleRule> {
        MKT_BEGIN_PROFILER();

        struct Entry {
            const Rml::PropertySource *mSource{};
            int mSpecificity{};
            UiStyleRule mRule{};
        };

        eastl::vector<Entry> entries{};

        for ( auto iterator{ element.IterateLocalProperties( nullptr ) }; !iterator.AtEnd(); ++iterator ) {
            const auto [name, property]{ *iterator };
            const auto *source{ property.source.get() };
            auto entry{ eastl::find_if( entries.begin(), entries.end(), [source]( const Entry &other ) { return other.mSource == source; } ) };

            if ( entry == entries.end() ) {
                entries.push_back( { .mSource = source, .mSpecificity = property.specificity } );
                entry = entries.end() - 1;

                if ( source ) {
                    entry->mRule.mSelector = ToEastl( source->rule_name );
                    entry->mRule.mFile = ToEastl( source->path );
                    entry->mRule.mLine = static_cast<u32>( eastl::max( source->line_number, 0 ) );
                }
            }

            entry->mRule.mProperties.emplace_back( ToEastl( name ), ToEastl( property.ToString() ) );
        }

        // Styles on the element itself win over any sheet.
        eastl::stable_sort( entries.begin(), entries.end(), []( const Entry &left, const Entry &right ) {
            return !left.mSource != !right.mSource ? !left.mSource : left.mSpecificity > right.mSpecificity;
        } );

        eastl::vector<UiStyleRule> rules{};

        for ( auto &entry: entries ) {
            Shorten( entry.mRule );
            rules.push_back( eastl::move( entry.mRule ) );
        }

        return rules;
    }

    auto GetElementBox( Rml::Element &element ) -> float4 {
        const auto offset{ element.GetAbsoluteOffset( Rml::BoxArea::Border ) };
        const auto size{ element.GetBox().GetSize( Rml::BoxArea::Border ) };
        return { offset.x, offset.y, size.x, size.y };
    }

    auto FindElementAt( const UiDocument &document, const float2 point ) -> Rml::Element * {
        auto *root{ document.GetRoot() };
        auto *found{ root && root->GetContext() ? root->GetContext()->GetElementAtPoint( { point.x, point.y } ) : nullptr };

        // Text, and parts that RmlUi adds such as a slider's track, stand for the element they are in.
        while ( found && found != root ) {
            auto *parent{ found->GetParentNode() };
            bool isChild{};

            for ( int index{}; parent && index < parent->GetNumChildren(); ++index ) {
                isChild |= parent->GetChild( index ) == found;
            }

            if ( isChild && !IsText( *found ) ) {
                return found;
            }

            found = parent;
        }

        return found;
    }

    auto ShowState( const UiDocument &document, const eastl::string_view id, const eastl::string_view state ) -> void {
        auto *root{ document.GetRoot() };

        if ( auto *element{ root ? root->GetElementById( Rml::String{ id.data(), id.size() } ) : nullptr } ) {
            element->SetPseudoClass( Rml::String{ state.data(), state.size() }, true );
        }
    }

}// namespace mikoto::ui
