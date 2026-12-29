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


// A screen effect of the project's own in a post-process material: the shader file, which effect in it, and the
// values of its parameters. The shader decides which parameters there are ( IScreenEffect in Mikoto.slang ).

#ifndef MIKOTO_MATERIAL_SCREEN_EFFECT_HH
#define MIKOTO_MATERIAL_SCREEN_EFFECT_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

namespace mikoto::material {

    /** What one parameter is set to: numbers, or an image. Parameters without one have the shader's own value. */
    struct ScreenEffectValue {
        eastl::string mName{};
        core::float4 mNumbers{ 0.0f };
        filesystem::Path mTexture{};

        MKT_NODISCARD auto operator==( const ScreenEffectValue &other ) const -> bool;
    };

    /** The project's effect of a material. */
    struct ScreenEffectSettings {
        filesystem::Path mShader{};
        eastl::string mEffect{}; /**< the struct's name; empty takes the file's first */
        eastl::vector<ScreenEffectValue> mValues{};

        auto SetValue( const ScreenEffectValue &value ) -> void;
        auto RemoveValue( eastl::string_view name ) -> void;

        MKT_NODISCARD auto FindValue( eastl::string_view name ) const -> const ScreenEffectValue *;
        MKT_NODISCARD auto operator==( const ScreenEffectSettings &other ) const -> bool;
    };

    /** Files below @p directory, or near it, are saved relative to it. */
    MKT_NODISCARD auto SerializeScreenEffect( const ScreenEffectSettings &settings, const std::filesystem::path &directory ) -> yaml::Node;
    MKT_NODISCARD auto DeserializeScreenEffect( const yaml::Node &node, const std::filesystem::path &directory ) -> ScreenEffectSettings;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_SCREEN_EFFECT_HH
