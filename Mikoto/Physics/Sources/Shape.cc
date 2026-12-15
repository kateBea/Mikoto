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

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Physics/Shape.hh>

namespace mikoto::physics {

    Shape::~Shape() = default;

    auto ColliderShapeDescription::operator==( const ColliderShapeDescription &rhs ) const -> bool {
        MKT_BEGIN_PROFILER();

        // Decomposing a rotating world matrix introduces tiny scale roundoff; don't recook every frame.
        const auto scaleTolerance{ glm::max( glm::abs( mScale ), glm::abs( rhs.mScale ) ) * 0.0001f };
        const bool sameScale{ glm::all( glm::lessThanEqual( glm::abs( mScale - rhs.mScale ), scaleTolerance ) ) };

        return mKind == rhs.mKind && mDimensions == rhs.mDimensions && mOffset == rhs.mOffset && mCenterOfMassOffset == rhs.mCenterOfMassOffset &&
               sameScale && mIsConvex == rhs.mIsConvex && mMutable == rhs.mMutable && mParts == rhs.mParts && mHeights == rhs.mHeights &&
               mSampleCount == rhs.mSampleCount && mPlaneDistance == rhs.mPlaneDistance && mVertices.data() == rhs.mVertices.data() &&
               mVertices.size() == rhs.mVertices.size() && mIndices.data() == rhs.mIndices.data() && mIndices.size() == rhs.mIndices.size() &&
               mPoints2D == rhs.mPoints2D && mLoop == rhs.mLoop;
    }
}// namespace mikoto::physics
