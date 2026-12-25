// Complete ABI3 replacement only. This file shares the synchronous core-0
// scratch owners of ProfileStore.cpp. No profile, Config, or file handle is
// kept on the call stack between frames. The marker is the boot interlock.
// Config replacement is the commit point. A marker surviving that rename
// requires a complete, matching installed set before ordinary startup.
namespace {
using package_storage::kWholeSetPending;
using package_storage::kMarkerStage;
using package_storage::kPendingBytes;
using package_storage::kMaxSetToken;
constexpr CommunicationBackendId kSetRoutes[] = {
    COMMS_BACKEND_DINPUT, COMMS_BACKEND_XINPUT,
    COMMS_BACKEND_GAMECUBE, COMMS_BACKEND_NINTENDO_SWITCH
};
enum class SetAccess : uint8_t { None, Marker, Record, Remove, Publication };
struct WholeUpload {
    uint64_t token = 0;
    Persistence::PackageConfigFacts baseline{}, installed{};
    uint32_t generation = 0;
    uint8_t count = 0, defaults[4]{};
    bool active = false;
    SetAccess access = SetAccess::None;
    const char *path = nullptr;
} upload;

bool WholeWriteAuthorized(void *context, PackageStorageFence::WriteKind kind, uint64_t token,
                          CheckedStorage::Operation op, const char *path, const char *destination) {
    using Op = CheckedStorage::Operation;
    using Writer = PackageStorageFence::WriteKind;
    if (context!=&upload || kind!=Writer::WholeSet || !token || token!=upload.token || !upload.active)
        return false;
    if (upload.access==SetAccess::Publication) {
        if (op==Op::Rename && SamePath(path,kPackageCurrent)) return false;
        return PackageWriteAuthorized(&package_call,Writer::Package,token,op,path,destination);
    }
    if (upload.access==SetAccess::Marker && op==Op::Rename)
        return SamePath(path,kMarkerStage) && SamePath(destination,kWholeSetPending);
    if (!upload.path || !path || destination || std::strcmp(path,upload.path)) return false;
    if (upload.access==SetAccess::Remove) return op==Op::Remove;
    if (upload.access!=SetAccess::Record && upload.access!=SetAccess::Marker) return false;
    return op==Op::OpenWrite || op==Op::Write || op==Op::Sync || op==Op::Close;
}

// Borrow the idle result slot used for root publication. Construct directly
// there to keep result temporaries out of LittleFS compaction call chains.
__attribute__((noinline)) bool RemoveWholeObject(const char *path, Kind kind) {
    upload.access=SetAccess::Remove; upload.path=path;
    ::new (&publication_result) Result(CheckedStorage::Remove(path,kind));
    if (publication_result)
        ::new (&publication_result) Result(CheckedStorage::Stat(path,nullptr,kind));
    upload.access=SetAccess::None; upload.path=nullptr;
    return publication_result.outcome==Outcome::NotFound;
}

__attribute__((noinline)) bool SaveWholeRecord() {
    const char *path=prepared_record.path;
    const size_t n=prepared_record.n;
    if (n>sizeof(publication_readback)) return false;
    upload.access=SetAccess::Record;
    upload.path=path;
    ::new (&publication_result) Result(package_call.storage->CheckedWrite(path,prepared_record.record,n,Kind::Record));
    if (publication_result)
        ::new (&publication_result) Result(package_call.storage->CheckedRead(path,publication_readback,n,Kind::Record));
    upload.access=SetAccess::None; upload.path=nullptr;
    return publication_result && !std::memcmp(prepared_record.record,publication_readback,n);
}

// Recovery has no usable directory. Accept only the bounded flat namespace
// produced by Fresh, this writer, and ordinary settings saves. No scan ever
// turns an arbitrary path into removal authority.
bool CheckWholeName(void *, const CheckedStorage::Entry &object) {
    if (object.directory) return false;
    const char *name=object.name;
    for (auto path : {package_storage::kSettingsStage,kMarkerStage,
                      kWholeSetPending,kPackageCurrent,kPackagePrior,kPackageStaged,
                      kControl,kControlTemp,"/ultimate-v2-0.bin","/ultimate-v2-1.bin",
                      "/ultimate-v2-0.tmp","/ultimate-v2-1.tmp"})
        if (SamePath(path,name)) return true;
    if (*name=='/') ++name;
    // ultpkg-00000001-00000001.bin through ultpkg-0000001e-00000001.bin.
    if (std::strlen(name)!=28 || std::strncmp(name,"ultpkg-000000",13) ||
        std::strcmp(name+15,"-00000001.bin")) return false;
    const char a=name[13], b=name[14];
    if ((a!='0' && a!='1') || !((b>='0' && b<='9') || (b>='a' && b<='f'))) return false;
    return !(a=='0' && b=='0') && !(a=='1' && b=='f');
}

__attribute__((noinline)) bool WholeSpace(uint8_t count) {
    CheckedStorage::Geometry g{};
    if (!CheckedStorage::Capacity(g) || !ExactGeometry(g) ||
        !CheckedStorage::Enumerate("/",CheckWholeName,nullptr)) return false;
    // No reclaim credit. One block per new record, two Config passes, one
    // simultaneous two-block root/control temp, marker, metadata (<= 64
    // names including scratch), four extra erase blocks and 16 KiB reserve.
    const uint64_t needed=(uint64_t(count)+16+2+1+12+4+4)*4096;
    return g.free_bytes>=needed;
}

void EncodeSetMarker(uint8_t *out, uint32_t incarnation) {
    std::memset(out,0,kPendingBytes);
    std::memcpy(out,"GS01",4);
    Put64(out+4,upload.token); Put32(out+12,incarnation); Put32(out+16,upload.generation);
    out[20]=upload.count;
    std::memcpy(out+21,upload.defaults,4);
    std::memcpy(out+28,upload.baseline.sha,32);
    Put32(out+60,Crc32(out,60));
}

__attribute__((noinline)) bool VerifySetMarker(const char *path=kWholeSetPending) {
    return CheckedStorage::ReadFile(path,publication_readback,kPendingBytes,Kind::Root) &&
        !std::memcmp(prepared_record.record,publication_readback,kPendingBytes);
}

__attribute__((noinline)) bool TrimWholeSet() {
    if (!RemoveWholeObject(package_storage::kSettingsStage,Kind::Config) ||
        !RemoveWholeObject(kPackagePrior,Kind::Config) ||
        !RemoveWholeObject(kPackageStaged,Kind::Config)) return false;
    for (uint32_t id=upload.count+1; id<=30; ++id) {
        if (!RecordPath(prepared_record.path,sizeof(prepared_record.path),id,1,false) ||
            !RemoveWholeObject(prepared_record.path,Kind::Record)) return false;
    }
    return true;
}

// Retry needs the unchanged, validated baseline Config for player preferences.
// The old roots and old profile records are never consulted in this path.
__attribute__((noinline)) bool ReadSetRetry(WholeUpload &saved) {
    if (!PackageStorageFence::Available() || PackageStorageFence::StickyFenced() ||
        PackageStorageFence::ObservedClassification()!=PackageStorageFence::Classification::WholeSetInterrupted ||
        persistence.IsConfigMutationFenced()) return false;
    auto *p=prepared_record.record;
    if (!CheckedStorage::ReadFile(kWholeSetPending,p,kPendingBytes,Kind::Root) ||
        !package_storage::SetMarkerValid(p)) return false;
    saved.token=Get64(p+4); saved.generation=Get32(p+16); saved.count=p[20];
    std::memcpy(saved.defaults,p+21,4);
    bool valid=false;
    auto &config=ConfigWriteCandidate();
    if (persistence.ObservePackageConfig(Persistence::PackageConfigFile::Current,
            config,saved.baseline,valid)!=Persistence::LoadResult::Loaded || !valid ||
        std::memcmp(saved.baseline.sha,p+28,32) ||
        config.ultimate_profile_store_incarnation!=Get32(p+12)) return false;
    return WholeSpace(saved.count);
}

__attribute__((noinline)) bool BeginWholeBaseline(ProfileStore &store) {
    BeginClassifierOwner();
    auto &reader=PackageReader(store,persistence);
    auto &w=PackageWorkspace();
    ClassifyNamespaceInto(reader,PackageOwners());
    const auto &state=w.classification;
    const bool valid=state.floor==Floor::Supported && state.logical==Logical::Committed &&
        !state.write_fenced && state.incarnation==store.Incarnation() && state.generation==store.Generation() &&
        state.incarnation && state.incarnation!=UINT32_MAX && state.generation && state.generation!=UINT32_MAX &&
        w.current.crc==persistence.ConfigGeneration(ConfigWriteCandidate()) &&
        reader.Config(kPackageCurrent,package_storage::kConfigBodyMaxBytes,w.scan_config) &&
        w.scan_config.source_valid && !std::memcmp(w.current.sha,w.scan_config.sha,32) &&
        !reader.ObservationFailed();
    if (valid) {
        ConfigWriteCandidate()=persistence.PackageConfigScratch();
        upload.generation=state.generation;
        upload.baseline.bytes=w.current.body_bytes; upload.baseline.crc=w.current.crc;
        std::memcpy(upload.baseline.sha,w.current.sha,32);
    }
    EndClassifierOwner();
    return valid;
}

bool BeginWholeConfig(Config &candidate) {
    if (candidate.managed_format!=1 || candidate.ultimate_profile_root_format!=3 ||
        candidate.ultimate_profile_store_format!=ProfileStore::kCompactConfigFormat ||
        candidate.ultimate_profiles_count || candidate.custom_modes_count || candidate.keyboard_modes_count ||
        candidate.profile_reference_token) return false;
    for (unsigned i=0; i<4; ++i) {
        auto *route=profile_selection::UniqueSavedBackend(candidate,kSetRoutes[i]);
        if (!route || upload.defaults[i]>upload.count) return false;
        route->default_mode_config=upload.defaults[i];
    }
    for (unsigned i=0; i<candidate.communication_backend_configs_count; ++i) {
        const auto &route=candidate.communication_backend_configs[i];
        if (!profile_selection::SupportedRoute(route.backend_id) && route.default_mode_config) return false;
    }
    ++candidate.ultimate_profile_store_incarnation;
    candidate.managed_sequence=0;
    candidate.game_mode_configs_count=0; candidate.rgb_configs_count=0;
    return true;
}
} // namespace

bool ProfileStore::WholeSetActive() const { return upload.active; }

bool ProfileStore::WholeSetRetry(uint64_t &token) const {
    token=0;
    if (!_recovery_only || package_owner_live || !_storage || _active_id) return false;
    package_owner_live=true;
    const bool allowed=ReadSetRetry(upload);
    if (allowed) token=upload.token;
    upload={}; package_owner_live=false;
    return allowed;
}

__attribute__((noinline)) ProfileStore::Status ProfileStore::FailWholeSet(Status status) {
    if (upload.active) {
        if (PackageStorageFence::WriteOwner()==this) PackageStorageFence::EndWrite(this);
        PackageStorageFence::Fence();
        _uncertain=true; _read_only_recovery=true; _ready=false; _package_visible=false;
    }
    upload={}; package_call={}; package_owner_live=false;
    return status;
}

__attribute__((noinline)) ProfileStore::Status ProfileStore::PrepareWholeSet(
        uint8_t count, const uint8_t defaults[4], uint64_t token) {
    if (!defaults || !count || count>30 || !token || token>kMaxSetToken) return Status::Invalid;
    if (package_owner_live || !_storage || _active_id || !_directory || !_next) return Status::Conflict;
    for (unsigned i=0; i<4; ++i) if (defaults[i]>count) return Status::Invalid;
    package_owner_live=true;
    if (_recovery_only) {
        if (!ReadSetRetry(upload) || token!=upload.token || count!=upload.count ||
            std::memcmp(upload.defaults,defaults,4)) return FailWholeSet(Status::ReadOnlyRecovery);
    } else {
        if (!_ready || _uncertain || _read_only_recovery || persistence.IsMutationFenced() ||
            !BeginWholeBaseline(*this)) return FailWholeSet(Status::Conflict);
        if (!WholeSpace(count)) return FailWholeSet(Status::Full);
        upload.token=token; upload.count=count; std::memcpy(upload.defaults,defaults,4);
    }
    auto &candidate=ConfigWriteCandidate();
    if (!BeginWholeConfig(candidate)) return FailWholeSet(Status::Invalid);
    ClearDirectory(*_next);
    _next->incarnation=candidate.ultimate_profile_store_incarnation;
    _next->generation=upload.generation+1; _next->managed_format=1;
    _next->high_water_id=count; _next->package_sequence=count;
    _next->last_identity.token=token+count;
    _next->last_result={Status::Ok,0,0,_next->generation};
    package_call={this,token,PackageWritePhase::Control,_storage};
    if (!PackageStorageFence::BeginWrite(this,PackageStorageFence::WriteKind::WholeSet,
                                        token,WholeWriteAuthorized,&upload))
        return FailWholeSet(Status::Conflict);
    upload.active=true;
    _package_visible=false; _management_snapshot_readable=false;
    if (!_recovery_only) {
        EncodeSetMarker(prepared_record.record,_next->incarnation-1);
        upload.access=SetAccess::Marker; upload.path=kMarkerStage;
    }
    return Status::Ok;
}

ProfileStore::Status ProfileStore::BeginWholeSet(uint8_t count, const uint8_t defaults[4], uint64_t token) {
    const auto status=PrepareWholeSet(count,defaults,token);
    if (status!=Status::Ok) return status;
    // Keep this first writable open shallow in case LittleFS has to repair
    // orphaned metadata. No other write until the synced marker is readable.
    if (!_recovery_only) {
        ::new (&publication_result) Result(package_call.storage->CheckedWrite(
            kMarkerStage,prepared_record.record,kPendingBytes,Kind::Root));
        if (!publication_result || !VerifySetMarker(kMarkerStage)) return FailWholeSet(Status::IoFailure);
        ::new (&publication_result) Result(CheckedStorage::Rename(kMarkerStage,kWholeSetPending,Kind::Root));
        upload.access=SetAccess::None; upload.path=nullptr;
        if (!publication_result || !VerifySetMarker()) return FailWholeSet(Status::IoFailure);
    }
    return TrimWholeSet() ? Status::Ok : FailWholeSet(Status::IoFailure);
}

namespace {
// The immutable frame belongs to the transport. Decode, validate and encode
// one record before entering any LittleFS call or returning a frame response.
struct WholeBodyLease {
    glyph_package::EnvelopePhase &phase;
    WholeBodyLease() : phase(*::new (publication_readback) glyph_package::EnvelopePhase{}) {
        static_assert(sizeof(phase)<=sizeof(publication_readback),"body lease size");
    }
    ~WholeBodyLease() { phase.Release(); phase.~EnvelopePhase(); }
};
}

__attribute__((noinline)) bool ProfileStore::PrepareWholeRecord(
        uint8_t index,const uint8_t *bytes,size_t size) {
    using namespace glyph_package;
    if (!bytes || !size || size>4865 || !wire::Scan(bytes,size,wire::Message::Body)) return false;
    WholeBodyLease owner;
    auto &phase=owner.phase;
    phase.request.operation=PackageOperation_CREATE_PACKAGE;
    phase.package={bytes,size,4865,true};
    phase.native.maximum=3336; phase.metadata.maximum=371;
    PackageBodyScope scope;
    auto &body=scope.Begin();
    if (!wire::FindSpan(bytes,size,5,phase.native) || !wire::FindSpan(bytes,size,7,phase.metadata) ||
        !DecodeCanonicalBody(phase,body) || body.version!=2 || body.display_rank!=index ||
        !LifecycleName(body.name)) return false;
    auto &candidate=ConfigWriteCandidate();
    const uint32_t id=index+1;
    AppendPackageRow(candidate,body,id);
    auto &row=candidate.game_mode_configs[index];
    ultimate_native::PayloadLease lease{};
    lease.bytes=phase.native.bytes; lease.size=phase.native.size; lease.live=true;
    _candidate_profile=UltimateProfile_init_default;
    _candidate_profile.schema_version=ultimate_native::kSchema;
    ultimate_native::Bind(_candidate_profile,lease);
    prepared_record.stream=pb_ostream_from_buffer(prepared_record.record+128,3341);
    const bool encoded=ValidateProfile(_candidate_profile,true) &&
        ultimate_native::CandidateView().engine_abi==ultimate_native::kBundleAbi &&
        SelectablePackageBody(body) &&
        ultimate_native::ContextMatches(ultimate_native::CandidateView(),row) &&
        pb_encode(&prepared_record.stream,UltimateProfile_fields,&_candidate_profile);
    _candidate_profile.native_payload={}; lease.Release();
    if (!encoded) return false;
    prepared_record.n=128+prepared_record.stream.bytes_written;
    if (!AppendAuthoringPayload(phase)) return false;
    HashBytes(bytes,size,control_publication_wire);
    const RecordIdentity identity{_next->incarnation,id,index,row.rgb_config,
        _next->generation,id,id,control_publication_wire,upload.baseline.sha};
    if (!FormatPreparedRecord(identity,prepared_record.stream.bytes_written) ||
        !RecordPath(prepared_record.path,sizeof(prepared_record.path),id,1,false)) return false;
    auto &entry=_next->entries[index];
    entry.id=id; entry.revision=1; entry.payload_version=ultimate_native::kSchema;
    entry.rank=index; entry.managed_format=1; entry.owned_row1=id; entry.owned_rgb1=row.rgb_config;
    std::memcpy(entry.name,body.name,sizeof(entry.name));
    for (unsigned i=0; i<4; ++i)
        if (upload.defaults[i]==id && !profile_selection::BoundPair(candidate,entry,index,kSetRoutes[i]))
            return false;
    // The root reader is idle from Begin through aggregate verification.
    HashBytes(prepared_record.record,prepared_record.n,RootReadWire()+32*index);
    return true;
}

ProfileStore::Status ProfileStore::AppendWholeSet(uint8_t index,const uint8_t *body,size_t size) {
    if (!upload.active || package_call.owner!=this) return Status::Conflict;
    if (index!=_next->count || index>=upload.count || !PrepareWholeRecord(index,body,size))
        return FailWholeSet(Status::Invalid);
    if (!SaveWholeRecord())
        return FailWholeSet(Status::IoFailure);
    ++_next->count;
    return Status::Ok;
}

__attribute__((noinline)) bool ProfileStore::PrepareWholeDirectory() {
    BeginClassifierOwner();
    auto &reader=PackageReader(*this,persistence);
    auto &work=PackageWorkspace();
    auto &candidate=ConfigWriteCandidate();
    const bool valid=reader.DescribeConfig(candidate,work.scan_config) && work.scan_config.source_valid &&
        EncodeDirectory(*_next,directory_publication_wire) &&
        ComputePackageAggregate(reader,work,candidate,0,RootReadWire()) &&
        !reader.ObservationFailed();
    if (valid) {
        upload.installed.bytes=work.scan_config.body_bytes;
        upload.installed.crc=work.scan_config.crc;
        std::memcpy(upload.installed.sha,work.scan_config.sha,32);
        std::memcpy(_next->managed_aggregate,directory_publication_wire+264,32);
        std::memcpy(_next->last_identity.digest,_next->managed_aggregate,32);
    }
    EndClassifierOwner();
    if (!valid || !EncodeDirectory(*_next,directory_publication_wire)) return false;
    auto *intent=initialization_owner.intent;
    EmptyIntent(intent); Put16(intent+4,4);
    Put32(intent+8,package_storage::kWholeSetOperation);
    Put32(intent+12,5); Put32(intent+16,3);
    return true;
}

namespace {
__attribute__((noinline)) bool PublishWholeDirectory() {
    upload.access=SetAccess::Publication;
    // No earlier incarnation can serve as a fallback. Both slots and the
    // control copy must agree exactly before the boot marker can be removed.
    for (unsigned slot=0; slot<2; ++slot) {
        if (!PreparePackageRoot(package_call.storage)) return false;
        RootPath(directory_publication_path,sizeof(directory_publication_path),slot);
        RootTemp(directory_publication_temp,sizeof(directory_publication_temp),slot);
        if (!ExecuteSegmentedPublication()) return false;
    }
    return PreparePackageControl(3,package_call.storage) && ExecuteSegmentedPublication();
}

__attribute__((noinline)) bool PublishWholeConfig() {
    package_call.phase=PackageWritePhase::Config;
    return persistence.PreparePackageConfig(ConfigWriteCandidate(),upload.baseline,upload.installed,
            package_call.owner,upload.token) &&
        persistence.PublishPreparedPackageConfig(Persistence::PackageInstall::ReplaceWholeSet)==
            Persistence::SaveResult::Saved;
}

__attribute__((noinline)) bool CheckWholePublication(ProfileStore &store,
                                                     const ProfileStore::Directory &directory) {
    EncodeSetMarker(prepared_record.record,directory.incarnation-1);
    if (!VerifySetMarker()) return false;
    BeginClassifierOwner();
    auto &reader=PackageReader(store,persistence);
    auto &work=PackageWorkspace();
    ClassifyNamespaceInto(reader,PackageOwners(),true);
    const auto &c=work.classification;
    const bool verified=!c.write_fenced && c.logical==Logical::Committed && c.floor==Floor::Supported &&
        c.incarnation==directory.incarnation && c.generation==directory.generation &&
        work.roots[2].intent.operation==package_storage::kWholeSetOperation &&
        !std::memcmp(work.roots[2].prefix+264,directory.managed_aggregate,32) &&
        !std::memcmp(work.current.sha,upload.installed.sha,32) && !reader.ObservationFailed();
    EndClassifierOwner();
    return verified;
}
}

ProfileStore::Status ProfileStore::FinishWholeSet() {
    if (!upload.active || package_call.owner!=this) return Status::Conflict;
    if (_next->count!=upload.count || !PrepareWholeDirectory()) return FailWholeSet(Status::Invalid);
    if (!PublishWholeDirectory() || !PublishWholeConfig() || !CheckWholePublication(*this,*_next) ||
        !RemoveWholeObject(kWholeSetPending,Kind::Root)) return FailWholeSet(Status::IoFailure);
    PackageStorageFence::EndWrite(this);
    PackageStorageFence::Classify(PackageStorageFence::Classification::ManagedHealthy);
    if (PackageStorageFence::MutationFenced()) return FailWholeSet(Status::UnknownOutcome);
    *_directory=*_next; *_other=*_next;
    _expected_incarnation=_next->incarnation; _required_root_format=3;
    _ready=true; _v2=true; _protected_ready=false; _package_visible=true;
    _uncertain=false; _read_only_recovery=false; _recovery_only=false; _root_invalid=false;
    _startup_refused=false; _startup_diagnostic="verified whole set";
    upload={}; package_call={}; package_owner_live=false;
    return Status::Ok;
}
