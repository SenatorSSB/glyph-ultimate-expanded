/* Persistent Ultimate profile store.  See the frozen multi-profile design. */
#ifndef _CORE_PROFILE_STORE_HPP
#define _CORE_PROFILE_STORE_HPP

#include "core/ProfileStoreStorage.hpp"
#include "core/ProfileStoreTransaction.hpp"
#include "modes/UltimateNativeProfile.hpp"

#include <config.pb.h>
#include <cstddef>
#include <cstdint>

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
namespace glyph_package { struct EnvelopePhase; }
class GlyphPackageSourceReader;
typedef struct _PackageResponse PackageResponse;
#endif

class ProfileStore {
  public:
    static constexpr uint8_t kCompactConfigFormat = 1;
    static constexpr size_t kMinimumAdmissionProfiles = 20;
    static constexpr size_t kMaxEntries = 64;
    static constexpr size_t kNameCapacity = 33;
    static_assert(
        kMaxEntries >= kMinimumAdmissionProfiles,
        "the persistent store admission floor is twenty profiles"
    );

    enum class Status : uint8_t {
        Ok,
        RecoveredPrevious,
        NotFound,
        Invalid,
        Conflict,
        Full,
        IoFailure,
        UnknownOutcome,
        MigrationRequired,
        MigrationFenced,
        ReadOnlyRecovery,
        Referenced,
        Aborted
    };

    struct Entry {
        uint32_t id = 0;
        uint32_t revision = 0;
        uint32_t previous_revision = 0;
        uint32_t payload_version = 0;
        uint32_t rank = 0;
        char name[kNameCapacity] = {};
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        uint8_t managed_format = 0, owned_row1 = 0, owned_rgb1 = 0;
#endif
    };

    struct TransactionResult {
        Status status = Status::NotFound;
        uint32_t id = 0;
        uint32_t revision = 0;
        uint32_t generation = 0;
    };

    // Internal in-RAM representation; its serialized form is explicitly
    // encoded in ProfileStore.cpp and never persisted as a native struct.
    struct Directory;

    explicit ProfileStore(ProfileStoreStorage *storage = nullptr);
    bool Begin(uint32_t expected_incarnation = 0, uint32_t required_root_format = 0);
    using TransactionIdentity = ProfileStoreTransactionIdentity;
    bool BeginRecovery(uint32_t expected_incarnation = 0, uint32_t required_root_format = 0);
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    // Validate the loaded managed Config against the same observation that
    // opens its directory. No receipt or storage state is cached for later.
    bool BeginManagedBoot(const Config &loaded);
    // Synchronous protocol3 owner boundary. The complete implementation must
    // clear body/native callbacks before returning; this declaration adds no
    // handler, admission, persistence or retry behavior.
    bool BeginOrdinaryStoreWrite(const TransactionIdentity *, uint32_t target_id);
    void EndOrdinaryStoreWrite();
    bool IsOrdinaryStoreWriteActive() const;
    bool BeginOrdinaryConfigWrite(const Config &);
    void EndOrdinaryConfigWrite();
    struct RichReadView {
        const uint8_t *metadata = nullptr, *sha = nullptr;
        size_t metadata_bytes = 0;
        uint32_t format = 0;
    };
    Status ReadRich(uint32_t id, uint32_t revision, UltimateProfile &, RichReadView &) const;
    void ReleaseRichRead() const;
    bool EditableRecord(const Entry &, const GameModeConfig &);
    bool DispatchPackage(glyph_package::EnvelopePhase &, PackageResponse &response);
    // Configurator-only complete replacement. Defaults are 1-based positions
    // (0 means no saved choice) for backend IDs 1, 2, 3 and 7. Items are zero-based.
    Status BeginWholeSet(uint8_t count, const uint8_t defaults[4], uint64_t token);
    Status AppendWholeSet(uint8_t index, const uint8_t *body, size_t bytes);
    Status FinishWholeSet();
    bool WholeSetActive() const;
    bool WholeSetRetry(uint64_t &token) const;
#endif


    struct CapacityInfo {
        uint64_t total_bytes = 0, used_bytes = 0, free_bytes = 0, reserve_bytes = 16384,
                 protected_bytes = 0, staging_bytes = 0;
        uint32_t block_size = 0, page_size = 0, admissible_profiles = 0;
        bool mutation_feasible = false;
    };
    enum class RecordHealth : uint8_t {
        Healthy,
        RecoveredPrevious,
        Missing,
        Corrupt,
        Unsupported
    };

    enum HealthFlag : uint32_t {
        FilesystemUnavailable = 1,
        RootInvalid = 2,
        MigrationFencedFlag = 4,
        TransactionUncertain = 8,
        ReadOnlyFlag = 16,
        LegacyUpgradeRequired = 32
    };

    CapacityInfo Capacity() const;
    RecordHealth Health(uint32_t id) const;
    uint32_t HealthFlags() const;
    bool IsTransactionUncertain() const;
    bool ReconcileTransaction();
    Status CollectGarbage();

    bool IsReady() const;
    bool IsReadOnlyRecovery() const;
    const char *FenceDiagnostic() const { return _startup_refused ? _startup_diagnostic : "runtime fence"; }
    bool MigrationPending() const;
    uint32_t LegacyMigrationId(size_t legacy_index) const;
    uint32_t Incarnation() const;
    uint32_t Generation() const;
    uint64_t LastTransactionToken() const;
    size_t Count() const;
    const Entry *EntryAt(size_t index) const;
    Status Read(uint32_t id, UltimateProfile &into, uint32_t *revision = nullptr) const;
    const UltimateProfile *Activate(uint32_t id, Status *status = nullptr, const GameModeConfig *row = nullptr);
    const UltimateProfile *ActiveProfile() const;
    const ultimate_native::PreparedView *ActiveNativeView() const { return _active_native.view.valid ? &_active_native.view : nullptr; }
    uint32_t ActiveId() const;
    uint32_t ActiveRevision() const { return _active_revision; }
    TransactionResult Create(
        const UltimateProfile &profile,
        const char *name,
        uint32_t rank,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult Update(
        uint32_t id,
        const UltimateProfile &profile,
        uint32_t expected_revision,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult Duplicate(
        uint32_t id,
        uint32_t expected_revision,
        const char *name,
        uint32_t rank,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult Rename(
        uint32_t id,
        const char *name,
        uint32_t expected_generation,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult Reorder(
        uint32_t id,
        uint32_t rank,
        uint32_t expected_generation,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult Delete(
        uint32_t id,
        uint32_t expected_generation,
        uint32_t referenced_id,
        uint32_t token,
        uint32_t request_digest
    );
    TransactionResult QueryTransaction(uint32_t token, uint32_t request_digest) const;
    TransactionResult QueryTransaction(uint64_t token) const;
    TransactionResult QueryTransaction(const TransactionIdentity &identity) const;
    TransactionResult Create(
        const UltimateProfile &,
        const char *,
        uint32_t,
        const TransactionIdentity &
    );
    TransactionResult Update(
        uint32_t,
        const UltimateProfile &,
        uint32_t,
        const TransactionIdentity &
    );
    TransactionResult Duplicate(
        uint32_t,
        uint32_t,
        const char *,
        uint32_t,
        const TransactionIdentity &
    );
    TransactionResult Rename(uint32_t, const char *, uint32_t, const TransactionIdentity &);
    TransactionResult Reorder(uint32_t, uint32_t, uint32_t, const TransactionIdentity &);
    TransactionResult Delete(uint32_t, uint32_t, uint32_t, const TransactionIdentity &);
    using LegacyReader = bool (*)(void *, size_t, UltimateProfile &);
    Status ImportLegacyStream(
        const Config &,
        const uint8_t source_digest[32],
        LegacyReader,
        void *,
        uint32_t *,
        size_t
    );
    bool PrepareCompact(Config &compact) const;
    bool ValidateCompactReceipt(const Config &compact) const;
    Status ImportLegacy(const Config &legacy, uint32_t *old_index_to_id, size_t mapping_capacity);
    Status CompleteMigration(const Config &compact);
    void ResetDiagnostic();
    const char *LastDiagnostic() const;

  private:
    const char *_startup_diagnostic = "store.not_observed";
    bool _startup_refused = false;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    friend class GlyphPackageSourceReader;
    bool BeginPackageObservation(bool recovery, const Config *managed_boot = nullptr);
    bool PrepareManagementTransaction(glyph_package::EnvelopePhase &, PackageResponse &);
    bool PrepareLifecycleTransaction(glyph_package::EnvelopePhase &, PackageResponse &);
    bool PreparePackageTransaction(glyph_package::EnvelopePhase &, PackageResponse &);
    Status PrepareWholeSet(uint8_t, const uint8_t *, uint64_t);
    bool PrepareWholeRecord(uint8_t, const uint8_t *, size_t);
    bool PrepareWholeDirectory();
    Status FailWholeSet(Status);
    bool ObservePackageTransaction(glyph_package::EnvelopePhase &, PackageResponse &);
    bool BeginPackageWriteScope();
    bool PublishPackageTransaction();
    bool PreparePackageConfigStage();
    bool PublishPackageConfigStage();
    void FinishPackageWriteScope(bool);
    void FinishPackageTransaction(glyph_package::EnvelopePhase &, PackageResponse &, bool);
    bool PreparePackageDispatch();
    void FinishPackageDispatch(bool);
    bool ReleasePackageDispatch();
    bool _package_visible = false;
    bool _management_snapshot_readable = false;
    bool ManagedInventoryVisible() const;
#endif
    bool ValidateManagedCompactReceipt(const Config &) const;
    bool PublishManagedDirectory(const Directory &);
    bool LoadDirectory();
    void PrepareBeginState(uint32_t expected, uint32_t required_root_format, bool recovery);
    void PrepareInitializedRoot(unsigned slot);
    enum class BootstrapAction : uint8_t { Complete, Refused, Reconcile, Initialize, PublishAndInitialize };
    BootstrapAction PrepareBootstrap(bool recovery);
    bool ExecuteBootstrap(BootstrapAction action);
    bool ReadRoot(uint8_t slot, Directory &out) const;
    bool WriteControl(const Directory &, uint32_t phase);
    bool PrepareControlPublication(const Directory &, uint32_t phase);
    bool PrepareDirectoryPublication(const Directory &);
    bool PrepareInitializeV2(const Directory &);
    bool LoadControl(Directory &, uint32_t &phase) const;
    bool InitializeV2(const Directory &seed);
    bool Admit(size_t staged_record_bytes, size_t records = 1);
    bool EvaluateAdmission(size_t staged_record_bytes, size_t records);
    bool Protected(uint32_t id, uint32_t revision) const;
    bool LoadProtectedRoot() const;
    TransactionResult Start(const TransactionIdentity &) const;
    void PrepareCommit(Directory &, uint32_t id, uint32_t revision, const TransactionIdentity &);
    void PublishPreparedCommit(const Directory &);
    bool PrepareRename(uint32_t id, const char *name, uint32_t generation, const TransactionIdentity &);
    bool PrepareReorder(uint32_t id, uint32_t rank, uint32_t generation, const TransactionIdentity &);
    bool PrepareDelete(uint32_t id, uint32_t generation, uint32_t referenced, const TransactionIdentity &);
    TransactionResult Commit(
        Directory &,
        uint32_t id,
        uint32_t revision,
        const TransactionIdentity &
    );
    bool _recovery_only = false;
    bool _uncertain = false;
    bool _v2 = false;
    bool _root_invalid = false;
    uint32_t _expected_incarnation = 0;
    uint32_t _required_root_format = 0;
    mutable bool _protected_ready = false;
    Directory *_next = nullptr;
    Directory *_other = nullptr;

    bool PublishDirectory(const Directory &next);
    void PrepareDirectoryRootPublication();
    bool PrepareDirectoryCompletion(const Directory &next);
    bool ReadProfile(
        uint32_t id,
        uint32_t revision,
        UltimateProfile &into,
        bool *unsupported = nullptr
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        , RichReadView *rich = nullptr
#endif
    ) const;
    enum class ReconcileAction : uint8_t { Refused, Complete, WriteCompleted, PublishAborted };
    ReconcileAction PrepareReconciliation();
    bool ExecuteReconciliation(ReconcileAction action);
    TransactionResult FinalizePreparedCreate();
    TransactionResult FinalizePreparedUpdate();
    void PrepareCreateRecord();
    void ExecutePreparedCreate();
    void PrepareUpdateRecord();
    void PrepareCreate();
    TransactionResult PrepareDuplicate(uint32_t id, uint32_t rev, const TransactionIdentity &t);
    bool PublishPreparedProfile();
    Status ExecuteLegacyImport();
    Status PublishImportedLegacyRecord();
    Status PublishImportedLegacyDirectory();
    bool PrepareImportedCompact(const Config &,uint32_t *,size_t);
    Status PrepareLegacyImport();
    Status PrepareImportedLegacyRecord(LegacyReader,void *,size_t);
    bool FinishImportedLegacyRecord(size_t,uint32_t *);
    bool PrepareProfileWrite(uint32_t id, uint32_t revision, const UltimateProfile &profile);
    bool ValidateProfile(const UltimateProfile &profile, bool managed = false) const;
    int Find(uint32_t id) const;
    TransactionResult BeginMutation(uint32_t token, uint32_t digest) const;
    void Finish(TransactionResult *result, uint32_t id, uint32_t revision) const;

    Directory *_directory = nullptr;
    UltimateProfile _active_profile = UltimateProfile_init_default;
    UltimateProfile _candidate_profile = UltimateProfile_init_default;
    ultimate_native::OwnedProgram _active_native;
    ultimate_native::PayloadLease _active_native_lease;
    uint32_t _native_generation = 0;
    uint32_t _active_id = 0;
    uint32_t _active_revision = 0;
    bool _ready = false;
    bool _read_only_recovery = false;
    ProfileStoreStorage *_storage = nullptr;
    ProfileStoreIoStage _last_io_stage = ProfileStoreIoStage::None;
};

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
static_assert(sizeof(ProfileStore::Entry)==56,"managed ownership reuses source entry padding");
static_assert(offsetof(ProfileStore::Entry,managed_format)==53&&offsetof(ProfileStore::Entry,owned_row1)==54&&offsetof(ProfileStore::Entry,owned_rgb1)==55,"frozen entry ownership offsets");
#endif
extern ProfileStore profile_store;

#endif
