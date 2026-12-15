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

#ifndef MIKOTO_SCRIPTING_DOTNET_HOST_HH
#define MIKOTO_SCRIPTING_DOTNET_HOST_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>

namespace mikoto::scripting {

    /**
     * The process's CoreCLR, through hostfxr ( .NET's native hosting, the "nethost" sample:
     * https://learn.microsoft.com/dotnet/core/tutorials/netcore-hosting ). The runtime loads on
     * first use from Resources/Scripting/Mikoto.ScriptCore.runtimeconfig.json and stays loaded:
     * CoreCLR cannot restart, so script assemblies unload through collectible contexts instead.
     */
    class DotnetHost final {
    public:
        /** A static [UnmanagedCallersOnly] method of Mikoto.ScriptCore, e.g. type
         * "Mikoto.Hosting.BehaviourHost" and method "Bind"; nullptr when .NET is unavailable or
         * the method is missing ( logged ).
         */
        MKT_NODISCARD static auto GetFunction( eastl::string_view type, eastl::string_view method ) -> void *;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_DOTNET_HOST_HH
