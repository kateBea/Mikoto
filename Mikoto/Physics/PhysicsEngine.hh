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

#ifndef MIKOTO_PHYSICS_PHYSICS_ENGINE_HH
#define MIKOTO_PHYSICS_PHYSICS_ENGINE_HH

#include <Core/Service.hh>

namespace mikoto::physics {

    // Shared Initialize/Shutdown/IsInitialized contract and state inherited from IService.
    // Implementations own process-wide SDK resources; scene worlds must shut down first.
    class IPhysicsEngine : public core::IService {
    public:
        ~IPhysicsEngine() override = default;
    };
}

#endif// MIKOTO_PHYSICS_PHYSICS_ENGINE_HH
