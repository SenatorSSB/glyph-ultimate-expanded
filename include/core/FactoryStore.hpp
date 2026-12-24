#pragma once
#include "core/CheckedStorage.hpp"
#include "core/PackageStorageFence.hpp"
#include <cstring>

// Boot-only Mk6 path, before any backend or core1 menu can access storage.
// Blank media and an empty, readable LittleFS namespace are separate proofs.
// I/O failure, a missing Config or an unrecognized file is never reset intent.
namespace glyph_factory {
constexpr size_t kPartitionBytes = 512u * 1024;

template <class Filesystem>
bool Mount(Filesystem &fs, const volatile uint8_t *start, size_t bytes) {
    if (!start || bytes != kPartitionBytes) return false;
    const uint8_t first = start[0];
    if (first == 0 || first == 0xff) {
        size_t pos = 1;
        while (pos < bytes && start[pos] == first) ++pos;
        if (pos == bytes && !fs.format()) return false;
    }
    // Autoformat remains disabled. No retry on damage or mount failure.
    return fs.begin();
}

struct Object {
    const char *path;
    const uint8_t *data;
    size_t size;
    CheckedStorage::Kind kind;
};
#include "core/FactoryFiles.inc"

// Write exactly one new object at a time. No delete, overwrite or rename
// operation is granted. The entire directory was just checked on core0.
inline bool Allow(void *context, PackageStorageFence::WriteKind kind, uint64_t token,
                  CheckedStorage::Operation op, const char *path, const char *to) {
    using CheckedStorage::Operation;
    return kind == PackageStorageFence::WriteKind::Factory && !token && !to &&
        context && path && !std::strcmp(path, static_cast<const Object *>(context)->path) &&
        (op == Operation::OpenWrite || op == Operation::Write ||
         op == Operation::Sync || op == Operation::Close);
}

__attribute__((noinline)) inline bool Install(const Object &object, CheckedStorage::File &file) {
    using namespace CheckedStorage;
    if (Stat(object.path, nullptr, object.kind).outcome != Outcome::NotFound ||
        !PackageStorageFence::BeginWrite(&object, PackageStorageFence::WriteKind::Factory,
                                        0, Allow, const_cast<Object *>(&object))) return false;
    // Keep the handle out of the first writable open's consistency stack.
    bool result = false;
    if (Open(file, object.path, true, object.kind)) {
        const bool synced = Write(file, object.data, object.size) && Sync(file);
        result = Close(file) && synced;
    }
    PackageStorageFence::EndWrite(&object);
    return result && !PackageStorageFence::StickyFenced();
}

__attribute__((noinline)) inline bool Verify(const Object &object, CheckedStorage::File &file) {
    using namespace CheckedStorage;
    size_t size = 0;
    if (!Stat(object.path, &size, object.kind) || size != object.size ||
        !Open(file, object.path, false, object.kind)) return false;
    uint8_t chunk[64];
    size_t at = 0;
    while (at < size) {
        const size_t count = size - at < sizeof(chunk) ? size - at : sizeof(chunk);
        const auto result = Read(file, chunk, count);
        if (!result || result.bytes != count || std::memcmp(chunk, object.data + at, count)) break;
        at += count;
    }
    return Close(file) && at == size;
}

__attribute__((noinline)) inline bool CheckGeometry() {
    CheckedStorage::Geometry geometry;
    return CheckedStorage::Capacity(geometry) && geometry.total_bytes == kPartitionBytes &&
        geometry.erase_bytes == 4096 && geometry.program_bytes == 256;
}

__attribute__((noinline)) inline bool SeedEmpty(CheckedStorage::File &file) {
    using namespace CheckedStorage;
    using namespace PackageStorageFence;
    if (!Available() || StickyFenced() || ObservedClassification() != PackageStorageFence::Classification::Unclassified)
        return false;
    bool empty = true;
    if (!Enumerate("/", [](void *flag, const Entry &) {
        *static_cast<bool *>(flag) = false;
        return true;
    }, &empty)) return false;
    if (!empty) return true;
    if (!CheckGeometry()) return false;

    // Existing Config is the final publication. Before it succeeds no profile
    // set can start. Recovery preserves partial files for explicit Fresh retry.
    Classify(PackageStorageFence::Classification::FactoryEmpty);
    for (const Object &object : kObjects) {
        if (!Install(object, file) || !Verify(object, file)) {
            Fence();
            return false;
        }
    }
    // Only the ordinary, independent Config and ProfileStore readers may
    // establish playable state and re-enable normal writes.
    Classify(PackageStorageFence::Classification::Unclassified);
    return true;
}
}
