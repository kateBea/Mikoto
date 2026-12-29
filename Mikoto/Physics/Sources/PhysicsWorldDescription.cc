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

#include <Physics/PhysicsWorldDescription.hh>

namespace mikoto::physics {

    auto GetGravityFor( const GravityBody body ) -> core::float3 {
        switch ( body ) {
            case GravityBody::eEarth:
                return { 0.0f, -9.80665f, 0.0f };
            case GravityBody::eMoon:
                return { 0.0f, -1.62f, 0.0f };
            case GravityBody::eMars:
                return { 0.0f, -3.721f, 0.0f };
            case GravityBody::eJupiter:
                return { 0.0f, -24.79f, 0.0f };
        }

        return { 0.0f, -9.80665f, 0.0f };// fallback: Earth
    }

    auto PhysicsWorldDescription::SetDimension( const PhysicsDimension dimension ) -> PhysicsWorldDescription & {
        mDimension = dimension;
        mRequired = dimension == PhysicsDimension::e2D ? kDefaultRequired2D : kDefaultRequired3D;
        return *this;
    }

    auto PhysicsWorldDescription::SetBackend( const eastl::optional<PhysicsBackend> backend ) -> PhysicsWorldDescription & {
        mBackend = backend;
        return *this;
    }

    auto PhysicsWorldDescription::Require( const PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription & {
        mRequired |= capabilities;
        return *this;
    }

    auto PhysicsWorldDescription::Prefer( const PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription & {
        mPreferred |= capabilities;
        return *this;
    }

    auto PhysicsWorldDescription::SetPreferred( const PhysicsCapabilityFlags capabilities ) -> PhysicsWorldDescription & {
        mPreferred = capabilities;
        return *this;
    }

    auto PhysicsWorldDescription::SetGravity( const core::float3 &gravity ) -> PhysicsWorldDescription & {
        mGravity = gravity;
        return *this;
    }

    auto PhysicsWorldDescription::SetLimits( const PhysicsWorldLimits &limits ) -> PhysicsWorldDescription & {
        mLimits = limits;
        return *this;
    }

    auto PhysicsWorldDescription::GetDimension() const -> PhysicsDimension {
        return mDimension;
    }

    auto PhysicsWorldDescription::GetBackend() const -> const eastl::optional<PhysicsBackend> & {
        return mBackend;
    }

    auto PhysicsWorldDescription::GetRequired() const -> PhysicsCapabilityFlags {
        return mRequired;
    }

    auto PhysicsWorldDescription::GetPreferred() const -> PhysicsCapabilityFlags {
        return mPreferred;
    }

    auto PhysicsWorldDescription::GetGravity() const -> const core::float3 & {
        return mGravity;
    }

    auto PhysicsWorldDescription::GetLimits() const -> const PhysicsWorldLimits & {
        return mLimits;
    }

    auto PhysicsWorldDescription::Resolve( const PhysicsCapabilityFlags available ) const -> PhysicsCapabilityFlags {
        return available & ( mRequired | mPreferred );
    }

    auto PhysicsWorldLimits::For( const core::u32 maxActors ) -> PhysicsWorldLimits {
        const PhysicsWorldLimits standard{};

        return PhysicsWorldLimits{
            .mMaxActors = maxActors,
            .mMaxActorPairs = standard.mMaxActorPairs / kDefaultMaxActors * maxActors,
            .mMaxContactConstraints = standard.mMaxContactConstraints / kDefaultMaxActors * maxActors,
            .mStepScratchBytes = standard.mStepScratchBytes / kDefaultMaxActors * maxActors,
        };
    }

    auto PhysicsSceneSettings::ToDescription() const -> PhysicsWorldDescription {
        auto description{ PhysicsWorldDescription{}
            .SetDimension( mDimension )
            .SetBackend( mBackend )
            .Require( mRequired )
            .SetPreferred( mPreferred )
            .SetGravity( GetGravityFor( mGravityBody ) ) };

        return description;
    }
}// namespace mikoto::physics
