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

#ifndef MIKOTO_CORE_SERIALIZER_HH
#define MIKOTO_CORE_SERIALIZER_HH

#include <Core/ReferenceCounted.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

namespace mikoto::core {

    /**
     * @brief Persistence contract for saving and restoring an existing object.
     * Concrete types define their format, filename rules and load-failure guarantees.
     * FileHandle arguments share ownership of the supplied file with the caller.
     */
    class ISerializable : public ReferenceCounted<ISerializable> {
    public:
        /** Allows destruction through the persistence interface. */
        ~ISerializable() override = default;

        /**
         * @brief Selects storage encoding for subsequent saves without rewriting existing files.
         * @param enabled True requests compressed storage; false requests raw storage.
         * @throws RuntimeException If enabling compression is unsupported by this concrete type.
         */
        virtual auto SetCompressionEnabled( bool enabled ) -> void = 0;

        /**
         * @brief Queries the encoding selected for subsequent saves.
         * @return True for compressed storage; false for raw storage, including unsupported compression.
         */
        MKT_NODISCARD virtual auto IsCompressionEnabled() const -> bool = 0;

        /**
         * @brief Writes this object's persistent state using its selected storage encoding.
         * @param filename Requested destination; concrete formats may normalize its extension.
         */
        virtual auto Serialize( const filesystem::Path& filename ) const -> void = 0;

        /**
         * @brief Restores this object's persistent state from a path.
         * @param filename Source file in a format supported by the concrete type.
         */
        virtual auto Deserialize( const filesystem::Path& filename ) -> void = 0;

        /**
         * @brief Saves this object using a supplied file reference and its selected encoding.
         * @param file File identifying the requested destination; the caller retains its handle.
         * Concrete types may normalize the actual destination's extension.
         */
        virtual auto Serialize( filesystem::FileHandle file ) const -> void = 0;

        /**
         * @brief Restores this object's persistent state using a supplied file reference.
         * @param file Source file handle; the caller retains shared ownership.
         */
        virtual auto Deserialize( filesystem::FileHandle file ) -> void = 0;
    };

    /** @brief Saves supplied objects and constructs the concrete type needed when loading. */
    class ISerializer {
    public:
        /** Allows destruction through the serializer interface. */
        virtual ~ISerializer() = default;

        /**
         * @brief Saves a supplied object's persistent state.
         * @param object Object to serialize, borrowed for the duration of the call.
         * @param savePath Requested destination, subject to the concrete format's filename rules.
         * @pre object is non-null.
         */
        virtual auto Serialize( const ISerializable* object, const filesystem::Path& savePath ) -> void = 0;

        /**
         * @brief Creates and restores an object of this serializer's concrete type.
         * @param loadPath Source file to load.
         * @return Owning reference to the restored object, or an empty reference when
         * no object is produced. Load errors follow the concrete serializer's error policy.
         */
        MKT_NODISCARD virtual auto Deserialize( const filesystem::Path& loadPath ) -> core::Ref<ISerializable> = 0;
    };
}

#endif// MIKOTO_CORE_SERIALIZER_HH
