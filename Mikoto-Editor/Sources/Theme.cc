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

#include <Core/Exception.hh>

#include <Theme/Theme.hh>

namespace mikoto::editor {
    auto Theme::SetCompressionEnabled( bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "Theme serialization does not support compression." );
        }
    }

    auto Theme::IsCompressionEnabled() const -> bool {
        return false;
    }



    auto Theme::Apply() -> void {
    }

    auto Theme::Serialize( const filesystem::Path &filename ) const -> void {
    }

    auto Theme::Deserialize( const filesystem::Path &filename ) -> void {
    }

    auto Theme::Serialize( filesystem::FileHandle file ) const -> void {
    }

    auto Theme::Deserialize( filesystem::FileHandle file ) -> void {
    }
}// namespace mikoto::editor
