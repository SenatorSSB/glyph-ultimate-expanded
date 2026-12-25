#include "core/ProfileSelection.hpp"
#include <atomic>
#include <cstring>
#include "core/AuthoringManifest.hpp"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
#include "core/ConfigWriteCandidate.hpp"
#include "core/Persistence.hpp"
#endif

namespace profile_selection {
namespace {
// Loads/stores only: no ARMv6-M atomic RMW helper or second mailbox owner.
std::atomic<uint32_t> pending_id{0};
CommunicationBackendId requested_backend = COMMS_BACKEND_UNSPECIFIED;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
bool brightness_request=false, brightness_saved=false;
#endif
}
bool Request(uint32_t id, CommunicationBackendId route) {
    if (!id || pending_id.load(std::memory_order_acquire)) return false;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    brightness_request=false;
#endif
    requested_backend = route;
    pending_id.store(id, std::memory_order_release);
    return true;
}
bool Request(uint32_t id) { return Request(id, COMMS_BACKEND_UNSPECIFIED); }
uint32_t Pending() { return pending_id.load(std::memory_order_acquire); }
CommunicationBackendId RequestedBackend() { return requested_backend; }
void Complete() { pending_id.store(0, std::memory_order_release); }

bool IsUsb(CommunicationBackendId backend) {
    return backend == COMMS_BACKEND_XINPUT || backend == COMMS_BACKEND_DINPUT ||
        backend == COMMS_BACKEND_NINTENDO_SWITCH;
}
bool Eligible(const GameModeConfig &mode, CommunicationBackendId backend) {
    if ((mode.mode_id == MODE_KEYBOARD || mode.keyboard_mode_config != 0) && !IsUsb(backend)) return false;
    if (mode.applicable_backends_count > sizeof(mode.applicable_backends) / sizeof(mode.applicable_backends[0])) return false;
    if (!mode.applicable_backends_count) return true;
    // Preserve Glyph's USB Keyboard visibility; ordinary selection explicitly
    // forces DInput, the sole backend that can execute Keyboard mode.
    if (mode.keyboard_mode_config != 0 && IsUsb(backend)) return true;
    for (size_t i = 0; i < mode.applicable_backends_count; ++i)
        if (mode.applicable_backends[i] == backend) return true;
    return false;
}
bool NativeTemplate(const GameModeConfig &mode) {
    return !package_ownership::Managed(mode) && mode.mode_id == MODE_ULTIMATE &&
        mode.ultimate_profile_engine == 1 && !mode.socd_pairs_count;
}
const ProfileStore::Entry *FindEntry(const ProfileStore &store, uint32_t id) {
    for (size_t i = 0; i < store.Count() && i < ProfileStore::kMaxEntries; ++i) {
        const auto *entry = store.EntryAt(i);
        if (entry && entry->id == id) return entry;
    }
    return nullptr;
}
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
namespace {
uint32_t editable_rows = 0;
CommunicationBackendId prepared_backend = COMMS_BACKEND_UNSPECIFIED;
}
bool RequestBrightness(uint8_t level) {
    if (Pending()) return false;
    brightness_request=true;
    pending_id.store(uint32_t(level)+1,std::memory_order_release);
    return true;
}
bool BrightnessSaved() { return brightness_saved; }

// Core 0 only, after the same idle admission as a selection. Reload durable
// settings so the save cannot publish unrelated live menu edits.
static bool SaveBrightness(uint8_t level) {
    auto &candidate=ConfigWriteCandidate();
    if (!persistence.IsAvailable() || persistence.IsMutationFenced() ||
        !profile_store.IsReady() || profile_store.IsReadOnlyRecovery() ||
        profile_store.IsTransactionUncertain() || profile_store.MigrationPending() ||
        profile_store.WholeSetActive() ||
        persistence.LoadConfigChecked(candidate)!=Persistence::LoadResult::Loaded ||
        candidate.ultimate_profile_store_format!=ProfileStore::kCompactConfigFormat ||
        candidate.ultimate_profile_store_incarnation!=profile_store.Incarnation() ||
        candidate.ultimate_profiles_count) return false;
    if (candidate.rgb_brightness==level) return true;
    const auto generation=persistence.ConfigGeneration(candidate);
    candidate.rgb_brightness=level;
    return validate_mode_destination(persistence,candidate) &&
        persistence.SaveConfigIfGenerationMatches(candidate,generation)==Persistence::SaveResult::Saved;
}
bool ServiceBrightness(uint32_t request) {
    if (!brightness_request || !request) return false;
    brightness_saved=SaveBrightness(static_cast<uint8_t>(request-1));
    Complete();
    return true;
}

bool SupportedRoute(CommunicationBackendId backend) {
    return IsUsb(backend) || backend == COMMS_BACKEND_GAMECUBE;
}
bool ConsumeBackendRequest(volatile uint32_t *scratch, bool watchdog_reboot,
                           Config &config, CommunicationBackendConfig &destination) {
    const uint32_t index = scratch[0];
    const bool backend_only = !scratch[1] && !scratch[2];
    scratch[0] = scratch[1] = scratch[2] = 0;
    if (!watchdog_reboot || !backend_only || !index ||
        index > config.communication_backend_configs_count ||
        index > sizeof(config.communication_backend_configs) / sizeof(CommunicationBackendConfig))
        return false;
    const auto &route = config.communication_backend_configs[index-1];
    if (IsUsb(route.backend_id)) config.default_usb_backend_config = index;
    else if (route.backend_id != COMMS_BACKEND_CONFIGURATOR) return false;
    destination = route;
    return true;
}

bool BoundPair(const Config &config, const ProfileStore::Entry &entry, size_t row, CommunicationBackendId backend) {
    if (!SupportedRoute(backend) || config.ultimate_profile_store_format != ProfileStore::kCompactConfigFormat ||
        config.ultimate_profile_root_format != 3 || config.managed_format != 1 || !config.managed_sequence ||
        config.ultimate_profiles_count || !config.ultimate_profile_store_incarnation ||
        row >= config.game_mode_configs_count || config.game_mode_configs_count > 30 ||
        !entry.id || !entry.revision || entry.payload_version != ultimate_native::kSchema ||
        entry.managed_format != 1 || entry.owned_row1 != row + 1) return false;
    const auto &mode = config.game_mode_configs[row];
    if (mode.managed_format != 1 || mode.mode_id != MODE_ULTIMATE ||
        mode.ultimate_profile_engine != 1 || mode.socd_pairs_count ||
        mode.ultimate_profile_id != entry.id || mode.ultimate_profile_config ||
        mode.keyboard_mode_config || mode.custom_mode_config ||
        entry.owned_rgb1 != mode.rgb_config || mode.rgb_config > config.rgb_configs_count ||
        mode.layout_plate < LAYOUT_PLATE_EVERYTHING || mode.layout_plate > LAYOUT_PLATE_PLATFORM_FIGHTER ||
        !mode.applicable_backends_count || mode.applicable_backends_count > 4 || !Eligible(mode, backend))
        return false;
    const auto length = strnlen(mode.name, sizeof(mode.name));
    if (!length || length > 17 || length >= sizeof(mode.name) ||
        !glyph_authoring::Utf8(reinterpret_cast<const uint8_t *>(mode.name), length) ||
        std::strncmp(entry.name, mode.name, sizeof(mode.name))) return false;
    for (size_t i = 0; i < mode.applicable_backends_count; ++i) {
        if (!SupportedRoute(mode.applicable_backends[i])) return false;
        for (size_t j = 0; j < i; ++j)
            if (mode.applicable_backends[j] == mode.applicable_backends[i]) return false;
    }
    for (auto icon : mode.menu_button_icon) if (unsigned(icon) > 45) return false;
    for (size_t i = 0; i < config.game_mode_configs_count; ++i) {
        const auto &other = config.game_mode_configs[i];
        if (row != i && (other.ultimate_profile_id == entry.id ||
            (mode.rgb_config && other.rgb_config == mode.rgb_config))) return false;
    }
    return true;
}

void Prepare(const Config &config, ProfileStore &store, CommunicationBackendId backend) {
    editable_rows = 0;
    prepared_backend = backend;
    if (!SupportedRoute(backend) || !store.IsReady() || store.IsReadOnlyRecovery() ||
        store.IsTransactionUncertain() || store.MigrationPending() ||
        store.Incarnation() != config.ultimate_profile_store_incarnation ||
        store.Count() > ProfileStore::kMaxEntries) return;
    size_t matches = 0;
    for (size_t i = 0; i < config.communication_backend_configs_count; ++i)
        if (config.communication_backend_configs[i].backend_id == backend) ++matches;
    if (matches != 1) return;
    for (size_t i = 0; i < store.Count(); ++i) {
        const auto *entry = store.EntryAt(i);
        if (!entry || !entry->owned_row1) continue;
        const size_t row = entry->owned_row1 - 1;
        if (BoundPair(config, *entry, row, backend) &&
            store.EditableRecord(*entry, config.game_mode_configs[row]))
            editable_rows |= uint32_t(1) << row;
    }
}
bool Prepared(size_t row) {
    return row < 30 && (editable_rows & (uint32_t(1) << row));
}
bool Prepared(size_t row, CommunicationBackendId backend) {
    return backend == prepared_backend && Prepared(row);
}

// Historical receipt replay must still resolve older bindings. New
// destinations additionally require BoundPair and EditableRecord.
bool SavedDefaultRow(const Config &config, uint32_t id, uint32_t binding,
                     CommunicationBackendId backend, size_t &row) {
    row=config.game_mode_configs_count;
    if(!id || backend==COMMS_BACKEND_UNSPECIFIED || backend==COMMS_BACKEND_CONFIGURATOR)return false;
    for(size_t i=0;i<config.game_mode_configs_count;++i) {
        const auto &mode=config.game_mode_configs[i];
        if(mode.ultimate_profile_id!=id || mode.mode_id!=MODE_ULTIMATE ||
           mode.ultimate_profile_config || mode.custom_mode_config || mode.keyboard_mode_config ||
           mode.managed_format!=unsigned(binding==0) || mode.ultimate_profile_engine!=unsigned(binding!=1) ||
           (binding!=1 && mode.socd_pairs_count) || !Eligible(mode,backend))continue;
        if(row!=config.game_mode_configs_count)return false;
        row=i;
    }
    return row!=config.game_mode_configs_count;
}
CommunicationBackendConfig *UniqueSavedBackend(Config &config, CommunicationBackendId backend) {
    CommunicationBackendConfig *target=nullptr;
    for(size_t i=0;i<config.communication_backend_configs_count;++i) {
        auto &candidate=config.communication_backend_configs[i];
        if(candidate.backend_id!=backend)continue;
        if(target)return nullptr;
        target=&candidate;
    }
    return target;
}
#endif
size_t BuildTargets(const Config &config, const ProfileStore &store,
    CommunicationBackendId backend, Target *targets, size_t capacity) {
    if (backend == COMMS_BACKEND_CONFIGURATOR || backend == COMMS_BACKEND_UNSPECIFIED) return 0;
    if (!targets || config.game_mode_configs_count > 30 || store.Count() > ProfileStore::kMaxEntries) return 0;
    size_t count = 0;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if (!store.IsReady()) return 0;
    for (size_t i = 0; i < store.Count() && count < capacity; ++i) {
        const auto *entry = store.EntryAt(i);
        if (!entry || !entry->owned_row1) continue;
        const size_t row = entry->owned_row1 - 1;
        if (!Prepared(row, backend) || !BoundPair(config, *entry, row, backend)) continue;
        size_t at = count;
        while (at > 0) {
            const auto *previous = FindEntry(store, targets[at - 1].profile_id);
            if (previous->rank <= entry->rank) break;
            targets[at] = targets[at - 1];
            --at;
        }
        targets[at] = {entry->id, static_cast<uint8_t>(row)};
        ++count;
    }
    return count;
#else
    bool native = false;
    for (size_t i = 0; i < config.game_mode_configs_count; ++i) {
        const auto &mode = config.game_mode_configs[i];
        if (package_ownership::Managed(mode) || !Eligible(mode, backend)) continue;
        if (config.ultimate_profile_store_format == ProfileStore::kCompactConfigFormat && mode.mode_id == MODE_ULTIMATE) {
            // Compact-mode character choices come from native store records.
            // Keep every Config context internally; only an eligible native
            // template can admit those choices to the selector.
            native = native || NativeTemplate(mode);
            continue;
        }
        if (count == capacity) return count;
        targets[count++] = {0, static_cast<uint8_t>(i)};
    }
    if (!native || !store.IsReady()) return count;
    const size_t first_native = count;
    for (size_t i = 0; i < store.Count(); ++i) {
        const auto *entry = store.EntryAt(i);
        if (!entry || package_ownership::Managed(*entry) || !entry->id || entry->payload_version != ultimate_native::kSchema) continue;
        bool duplicate = false;
        for (size_t j = first_native; j < count; ++j) duplicate |= targets[j].profile_id == entry->id;
        if (duplicate) continue;
        if (count == capacity) return count;
        size_t at = count;
        // Stable insertion: display rank first, directory order for equal rank.
        while (at > first_native) {
            const auto *previous = FindEntry(store, targets[at - 1].profile_id);
            if (!previous || previous->rank <= entry->rank) break;
            targets[at] = targets[at - 1];
            --at;
        }
        targets[at] = {entry->id, 0};
        ++count;
    }
    return count;
#endif
}
} // namespace profile_selection
