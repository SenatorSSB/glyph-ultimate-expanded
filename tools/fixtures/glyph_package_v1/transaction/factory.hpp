#include "core/FactoryStore.hpp"
// Private to the NOR test process. Produce all managed objects via the actual
// package request decoder, admission, writer and reader in this checkout.
namespace factory_test {
using namespace test;
#include "factory_base.inc"
struct FactoryBody { const uint8_t *bytes; size_t size; };
#include "StarterProfiles.inc"
static_assert(sizeof(kStarters) / sizeof(*kStarters) == 4, "four approved starters");

Bytes baseline() {
    Config seed = default_config;
    seed.ultimate_profile_store_format = 1;
    seed.ultimate_profile_store_incarnation = 1;
    seed.ultimate_profile_root_format = 2;
    ConfigValidationError error{};
    need(persistence.ValidateConfig(seed, error), error.message);
    size_t size = 0;
    need(pb_get_encoded_size(&size, Config_fields, &seed) && size <= package_storage::kConfigBodyMaxBytes, "initial Config bounds");
    Bytes raw(8 + size);
    auto stream = pb_ostream_from_buffer(raw.data() + 8, size);
    need(pb_encode(&stream, Config_fields, &seed), "initial Config encoding");
    Put32(raw.data(), size);
    Put32(raw.data() + 4, Crc32(raw.data() + 8, size));
    return raw;
}

void seed() {
    ProfileStore::Directory base{};
    base.generation = base.incarnation = 1;
    Bytes root(kDirectoryWireBytes), control(16 + kDirectoryWireBytes);
    need(EncodeDirectory(base, root.data()), "initial root");
    Put32(control.data(), kControlMagic);
    Put32(control.data() + 4, 2);
    Put32(control.data() + 8, root.size());
    Put32(control.data() + 12, Crc32(control.data(), 12) ^ Crc32(root.data(), root.size()));
    std::copy(root.begin(), root.end(), control.begin() + 16);
    const Files initial = {{kPackageCurrent, baseline()}, {kControl, control},
        {"/ultimate-v2-0.bin", root}, {"/ultimate-v2-1.bin", root}};
    need(lfs_format(&fs, &cfg) == 0 && lfs_mount(&fs, &cfg) == 0, "blank simulated NOR");
    mounted = true;
    for (const auto &item : initial) {
        lfs_file_t f{};
        need(!lfs_file_open(&fs, &f, item.first.c_str(), LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL)
             && lfs_file_write(&fs, &f, item.second.data(), item.second.size()) == int(item.second.size())
             && !lfs_file_close(&fs, &f), "seed simulated V2 namespace");
    }
    need(files() == initial, "exact initial namespace");
}

void apply(uint32_t token, const FactoryBody *body, CommunicationBackendId route = COMMS_BACKEND_UNSPECIFIED) {
    Config snapshot{};
    need(persistence.LoadConfigChecked(snapshot) == Persistence::LoadResult::Loaded &&
         profile_store.Begin(snapshot.ultimate_profile_store_incarnation, snapshot.ultimate_profile_root_format)
         && !profile_store.IsReadOnlyRecovery(), profile_store.FenceDiagnostic());
    PackageEnvelope req{};
    req.protocol_version = body ? 3 : 4;
    req.request_token = token;
    req.expected_store_generation = profile_store.Generation();
    req.expected_store_incarnation = profile_store.Incarnation();
    req.expected_config_generation = persistence.ConfigGeneration(snapshot);
    req.has_expected_config_sha256 = true;
    const auto raw = files().at(kPackageCurrent);
    HashBytes(raw.data() + 8, raw.size() - 8, req.expected_config_sha256);
    glyph_package::BorrowedSpan span{};
    if (body) {
        req.operation = PackageOperation_CREATE_PACKAGE;
        span = {body->bytes, body->size, 4865, true};
        req.package_body.funcs.encode = glyph_package::wire::EncodeSpan;
        req.package_body.arg = &span;
    } else {
        req.operation = PackageOperation_SET_PACKAGE_DEFAULT;
        req.target_id = req.expected_revision = 1;
        req.connection_backend = route;
    }
    PackageResponse result{};
    need(dispatch(encoded_envelope(req), result), "factory request");
    need(result.status == ProfileStoreStatus_PROFILE_STORE_OK &&
         result.logical == PackageLogicalDisposition_COMMITTED &&
         result.profile_id == (body ? token : 1) && result.profile_revision == 1,
         "factory transaction " + std::to_string(token) + " rejected " + std::to_string(result.status));
}

int generate(const char *out) {
    output_dir = out;
    need(persistence.SetValidator(validate_glyph_config), "validator");
    seed();
    uint32_t token = 0;
    for (const auto &starter : kStarters) {
        apply(++token, &starter);
        output(path("body-" + std::to_string(token) + ".pb"), Bytes(starter.bytes, starter.bytes + starter.size));
    }
    for (auto route : {COMMS_BACKEND_XINPUT, COMMS_BACKEND_DINPUT,
                       COMMS_BACKEND_NINTENDO_SWITCH, COMMS_BACKEND_GAMECUBE})
        apply(++token, nullptr, route);
    need(profile_store.Begin(1, 3) && !profile_store.IsReadOnlyRecovery() &&
         profile_store.Count() == 4, "complete managed set");
    dump_files(path("namespace.bin"));
    output(path("after.nor"), nor);
    shutdown();
    return 0;
}

// Exact production boot and package admission, with GPIO, display, mounting
// and backend construction at the simulated hardware boundary.
struct Filesystem {
    bool format() { return lfs_format(&fs, &cfg) == 0; }
    bool begin() { return mounted = lfs_mount(&fs, &cfg) == 0; }
};
// A loaded Config and the mounted namespace are independent boot inputs.
// Check the receipt against the caller's copy, even with matching IDs.
int managed_boot_check(bool fail_tail) {
    using namespace CheckedStorage;
    static Config loaded;
    const auto before = nor;
    need(persistence.LoadConfigChecked(loaded)==Persistence::LoadResult::Loaded &&
         profile_store.BeginManagedBoot(loaded), "healthy managed boot");
    if (fail_tail) {
        static unsigned chunks = 0;
        SetFaultHook([](Kind, Operation op, Phase phase, const char *name) {
            if (phase==Phase::Before && op==Operation::Read && name &&
                !std::strcmp(name,"/extra.bin") && ++chunks==2) return Fault::Fail;
            return Fault::None;
        });
        need(!profile_store.BeginManagedBoot(loaded) && chunks==2, "late read failure must block boot");
        SetFaultHook(nullptr);
    } else {
        loaded.rgb_brightness = loaded.rgb_brightness==10 ? 11 : 10;
        need(!profile_store.BeginManagedBoot(loaded) && !profile_store.IsReady(),
             "live Config digest mismatch must block boot");
    }
    need(nor==before && !programs && !erases, "managed checks never write");
    no_handles();
    shutdown();
    return 0;
}

int boot(const char *input_file, const char *out, const char *cut_index) {
    output_dir = out;
    nor = input(input_file);
    need(nor.size() == kNorBytes, "exact FS size");
    const auto old = nor;
    Filesystem mount;
    need(!glyph_factory::Mount(mount, nor.data(), nor.size() - 1), "wrong geometry");
    need(nor == old && !programs && !erases, "no formatting on size mismatch");
    glyph_factory::Mount(mount, nor.data(), nor.size());
    target = std::strtoull(cut_index, nullptr, 10);
    trace_enabled = true;
    static unsigned observations = 0;
    CheckedStorage::SetFaultHook([](CheckedStorage::Kind kind, CheckedStorage::Operation op,
                                    CheckedStorage::Phase phase, const char *name) {
        if (phase==CheckedStorage::Phase::Before && op==CheckedStorage::Operation::Stat &&
            name && !std::strcmp(name,package_storage::kWholeSetPending)) ++observations;
        return hook(kind,op,phase,name);
    });
    boot_probe::config = default_config;
    boot_probe::setup();
    CheckedStorage::SetFaultHook(nullptr);
    trace_enabled = false;
    const bool normal = boot_probe::state.outcome == boot_probe::BootOutcome::Normal;
    need(boot_probe::publications == 1 && boot_probe::backend_initializations == unsigned(normal)
         && (normal || boot_probe::recovery_visible), "single boot outcome and visible recovery");
    need(target == SIZE_MAX || (!normal && fault_hit), "injected I/O failure cannot reach gameplay");
    if (normal) need(profile_store.IsReady() && !profile_store.IsReadOnlyRecovery() &&
                     !persistence.IsMutationFenced(), "boot validates persistent state");
    if (old == nor) need(programs == 0 && erases == 0, "unchanged boot never writes");
    CheckedStorage::Geometry geometry{};
    if (mounted) need(bool(CheckedStorage::Capacity(geometry)), "capacity observation");
    std::cout << "{\"normal\":" << normal << ",\"used_bytes\":" << geometry.used_bytes
              << ",\"free_bytes\":" << geometry.free_bytes
              << ",\"observations\":" << observations
              << ",\"events\":" << events.size() << ",\"programs\":" << programs
              << ",\"erases\":" << erases << "}\n";
    dump_files(path("namespace.bin"));
    output(path("after.nor"), nor);
    trace();
    delete boot_probe::recovery_configurator;
    shutdown();
    return 0;
}
}
