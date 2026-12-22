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

#ifndef MIKOTO_THEME_THEME_MANAGER_HH
#define MIKOTO_THEME_THEME_MANAGER_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>
#include <Theme/Theme.hh>
#include <Theme/ThemeSerializer.hh>

namespace mikoto::editor {
    
    // TODO: Will highly likely be removed, there is no need for this.
    // I will probably just define a Theme interface that any GUI can use, namely RmUI, ImGui, etc.
    class ThemeManager final : public core::IService, public core::Singleton<ThemeManager> {
    public:
        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto ApplyTheme(std::string_view name) -> void;

        auto LoadTheme() -> Theme*;
        auto SaveTheme(Theme* theme) -> void;

        MKT_NODISCARD auto GetTheme(eastl::string_view name) -> Theme*;

        ~ThemeManager() override = default;

    private:
        eastl::unique_ptr<ThemeSerializer> mSerializer{};
        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<Theme>> mThemes{};
    };
}

#endif// MIKOTO_THEME_THEME_MANAGER_HH

