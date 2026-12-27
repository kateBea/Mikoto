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


#ifndef MIKOTO_THREADING_THREAD_PRIORITY_HH
#define MIKOTO_THREADING_THREAD_PRIORITY_HH

namespace mikoto::threading {

    /** The calling thread lets the rest of the program go first from now on. For threads made for one long job. */
    auto RunInBackground() -> void;
}// namespace mikoto::threading

#endif// MIKOTO_THREADING_THREAD_PRIORITY_HH
