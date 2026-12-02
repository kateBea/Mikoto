#    Copyright 2026 ケイト
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# SlugHorn 0.0.2 separates the empty literal and suffix in its two _cv
# declarations. MSVC's C++26 mode diagnoses this as C5311; SlugHorn's /WX then
# stops the build. Joining the suffix preserves overloads and generated code.
# https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warnings-c5200-through-c5399
# https://github.com/AlphaPixel/slughorn/blob/v0.0.2/slughorn/slughorn.hpp
function(mikoto_fix_slughorn_literal_operators source_dir)
    set(header "${source_dir}/slughorn/slughorn.hpp")
    file(READ "${header}" contents)
    set(original "operator\"\" _cv(")
    set(corrected "operator\"\"_cv(")
    string(FIND "${contents}" "${original}" original_position)
    if(NOT original_position EQUAL -1)
        string(REPLACE "${original}" "${corrected}" contents "${contents}")
        file(WRITE "${header}" "${contents}")
    else()
        string(FIND "${contents}" "${corrected}" corrected_position)
        if(corrected_position EQUAL -1)
            message(FATAL_ERROR "SlugHorn's literal operators changed; review the Mikoto C++26 compatibility patch.")
        endif()
    endif()
endfunction()
