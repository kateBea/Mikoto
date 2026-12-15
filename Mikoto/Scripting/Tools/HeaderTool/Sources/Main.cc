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


// MikotoHeaderTool <output.gen.cc> <header>...
// Reads the MKT_ markers of a native script module's headers and writes the source that
// describes them ( HeaderTool.hh ). Unchanged output is not rewritten, so the module does not
// recompile when only comments changed.

#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

#include "../HeaderTool.hh"

namespace mikoto::headertool {

    static auto ReadFile( const std::filesystem::path &path ) -> std::string {
        std::ifstream stream{ path, std::ios::binary };

        if ( !stream ) {
            throw std::runtime_error( "cannot read " + path.string() );
        }

        return { std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    }

    static auto Run( int count, char **arguments ) -> int {
        if ( count < 2 ) {
            std::cerr << "usage: MikotoHeaderTool <output.gen.cc> <header>...\n";
            return 1;
        }

        const std::filesystem::path output{ arguments[1] };
        std::vector<std::filesystem::path> reflected{};
        HeaderContents contents{};

        for ( int index{ 2 }; index < count; ++index ) {
            const auto header{ std::filesystem::absolute( arguments[index] ).lexically_normal() };

            try {
                auto parsed{ ParseHeader( header, ReadFile( header ) ) };
                CheckSpecifiers( parsed );

                if ( parsed.mClasses.empty() && parsed.mEnums.empty() ) {
                    continue;
                }

                reflected.push_back( header );
                std::move( parsed.mClasses.begin(), parsed.mClasses.end(), std::back_inserter( contents.mClasses ) );
                std::move( parsed.mEnums.begin(), parsed.mEnums.end(), std::back_inserter( contents.mEnums ) );
            }
            catch ( const HeaderError &error ) {
                // The format IDEs and MSVC use, so the message links to the line.
                std::cerr << header.string() << "(" << error.mLine << "): error: " << error.what() << "\n";
                return 1;
            }
        }

        const auto text{ WriteReflection( reflected, contents ) };

        std::error_code error{};

        if ( std::filesystem::exists( output, error ) && ReadFile( output ) == text ) {
            return 0;
        }

        std::filesystem::create_directories( output.parent_path(), error );
        std::ofstream stream{ output, std::ios::binary | std::ios::trunc };
        stream << text;
        return stream ? 0 : 1;
    }

}// namespace mikoto::headertool

auto main( int count, char **arguments ) -> int {
    try {
        return mikoto::headertool::Run( count, arguments );
    }
    catch ( const std::exception &error ) {
        std::cerr << "MikotoHeaderTool: error: " << error.what() << "\n";
        return 1;
    }
}
