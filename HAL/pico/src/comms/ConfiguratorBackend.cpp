/*
 * This file is part of HayBox
 * Copyright (C) 2024 Jonathan Haylett
 *
 * HayBox is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This software is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this software. If not, see <http://www.gnu.org/licenses/>.
 */

#include "comms/ConfiguratorBackend.hpp"
#include <new>

#include "core/InputSource.hpp"
#include "core/Persistence.hpp"
#include "core/ProfileStore.hpp"
#include "core/PackageOwnership.hpp"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
#include "core/PackageRequestWire.hpp"
#include "core/PackageStorageFormat.hpp"
#include "core/RichProfileReadWire.hpp"
#endif
#include "core/ConfigWriteCandidate.hpp"
#include "core/ProfileStoreRequestIdentity.hpp"
#include "core/ResourceDiagnostics.hpp"
#include "core/ProfileStoreFaultControls.hpp"
#include "core/RuntimeIdentityWire.hpp"
#include "core/config_validation.hpp"
#include "reboot.hpp"
#include "arduino/Adafruit_USBD_Device.h"

#include <pb_arduino.h>
#include <pb_decode.h>
#include "modes/UltimateNativeProfile.hpp"
#include <pb_encode.h>
#include "core/ProfileStoreReadTrace.hpp"
#include <cstdio>
#include <cstring>

namespace {
// TinyUSB's ordinary write can wait forever while a connected host stops
// draining TX. Only hand it bytes already admitted by its FIFO. The single
// core0 producer owns this response; USB IRQs can only increase free space.
class ProfilePacketWriter final : public Print {
  public:
    explicit ProfilePacketWriter(CoordinatedCdcStream &stream) : _stream(stream), _start(millis()) {}
    size_t write(uint8_t byte) override { return write(&byte, 1); }
    size_t write(const uint8_t *bytes, size_t length) override {
        size_t sent = 0;
        while (sent < length && static_cast<uint32_t>(millis() - _start) < 2000u) {
            const int available = _stream.availableForWrite();
            if (available > 0) {
                const size_t count = length - sent < static_cast<size_t>(available)
                    ? length - sent : static_cast<size_t>(available);
                const size_t written = _stream.writeAvailable(bytes + sent, count);
                sent += written;
                _accepted += written;
                _stream.serviceTx();
                if (written != 0) continue;
            }
            _stream.serviceTx();
            delay(1);
        }
        return sent;
    }
    size_t accepted() const { return _accepted; }
    bool finish() {
        while (static_cast<uint32_t>(millis() - _start) < 2000u) {
            _stream.serviceTx();
            if (_stream.txSubmitted()) return true;
            delay(1);
        }
        return false;
    }
  private:
    size_t _accepted = 0;
    CoordinatedCdcStream &_stream;
    uint32_t _start;
};
}

bool ConfiguratorBackend::WriteProfilePacket(Command command, const uint8_t *bytes, size_t length, size_t *accepted, bool *flushRequested) {
    ProfilePacketWriter writer(_base_stream);
    // A failed packet may have left a prefix on the wire. Delimit it before
    // starting a fresh COBS encoder; do not retain failed encoder state.
    if (_profile_tx_needs_sync && writer.write(uint8_t{0}) != 1) return false;
    packetio::COBSPrint packet(writer);
    const bool encoded = packet.write(static_cast<uint8_t>(command)) == 1 &&
        packet.write(bytes, length) == length && packet.end();
    if (accepted) *accepted = writer.accepted();
    if (flushRequested) *flushRequested = encoded;
    const bool ok = encoded && writer.finish();
    _profile_tx_needs_sync = !ok;
    return ok;
}

#if GLYPH_STRICT_HARDENING_CANDIDATE
// Small candidate-only frames are emitted before the suspected synchronous
// phases. The host journals these before waiting for the final response. No
// flash writes, watchdog, IRQ/core1 instrumentation, or stack-sized protobuf.
bool ConfiguratorBackend::TraceProfileStage(const ProfileStoreRequest &request, uint32_t stage, uint32_t value) {
    if (!kStrictHardeningCandidate || !request.liveness_trace) return true;
    uint8_t bytes[32]; size_t count = 0;
    auto varint = [&](uint64_t value) {
        do { bytes[count++] = uint8_t(value & 127u) | (value > 127u ? 128u : 0u); value >>= 7; } while(value);
    };
    varint(8); varint(request.protocol_version);
    varint(16); varint(request.request_token);
    varint(42u << 3); varint(stage);
    varint(43u << 3); varint(value);
    return WriteProfilePacket(CMD_PROFILE_STORE, bytes, count);
}

#endif

ConfiguratorBackend::ConfiguratorBackend(
    InputState &inputs,
    InputSource **input_sources,
    size_t input_source_count,
    Config &config,
    Stream &stream
)
    : CommunicationBackend(inputs, input_sources, input_source_count),
      _coordinated_stream(stream),
      _in(_coordinated_stream),
      _out(_coordinated_stream),
      _base_stream(_coordinated_stream),
      _config(config) {

    TinyUSBDevice.setID(0x2E8A, 0x1092);
}

CommunicationBackendId ConfiguratorBackend::BackendId() {
    return COMMS_BACKEND_CONFIGURATOR;
}

// Delimiter-writer scratch ends before command dispatch enters storage.
static __attribute__((noinline)) bool SendProfileDelimiter(CoordinatedCdcStream &stream) {
    ProfilePacketWriter writer(stream);
    return writer.write(uint8_t{0}) == 1;
}
void ConfiguratorBackend::SendReport() {
    int data = ReadByte();
    if (data < 0) {
        if (data == _in.EOP) {
            SkipToNextPacket();
        }
        return;
    }

    Command command = (Command)data;
    const bool wide = command == CMD_PROFILE_STORE_WIDE;
    if (profile_store.WholeSetActive() && !wide && command != CMD_RUNTIME_IDENTITY) {
        SkipToNextPacket();
        static constexpr uint8_t busy[] = "Set incomplete. Reconnect Glyph";
        WriteProfilePacket(CMD_ERROR, busy, sizeof(busy)-1);
        return;
    }
    if (_profile_tx_needs_sync && command != CMD_PROFILE_STORE && !wide) {
        // Legacy command responses share the physical stream. They must also
        // terminate a partial ProfileStore frame before using their encoder.
        if (!SendProfileDelimiter(_base_stream)) {
            SkipToNextPacket();
            return;
        }
        _profile_tx_needs_sync = false;
    }
    switch (command) {
        case CMD_GET_DEVICE_INFO:
            HandleGetDeviceInfo();
            break;
        case CMD_GET_CONFIG:
            HandleGetConfig();
            break;
        case CMD_PROFILE_STORE_WIDE:
            HandleWholeSet();
            return;
        case CMD_PROFILE_STORE:
            // HandleProfileStore consumes the complete framed request through
            // ReadPacket(), which advances the PacketIO reader after EOP (or
            // starts its documented delimiter-based resynchronization).
            // Returning here avoids advancing a second time and dropping the
            // following valid request. Other configurator commands retain
            // their existing packet-ownership lifecycle below.
            HandleProfileStore();
            return;
        case CMD_RUNTIME_IDENTITY:
            HandleRuntimeIdentity();
            return;
        case CMD_REBOOT_FIRMWARE:
            reboot_firmware();
            break;
        case CMD_REBOOT_BOOTLOADER:
            reboot_bootloader();
            break;
        case CMD_UNSPECIFIED:
        default:
            HandleUnknownCommand(command);
            break;
    }

    SkipToNextPacket();
}

bool ConfiguratorBackend::HandleRuntimeIdentity() {
    uint8_t request[runtime_identity::kRequestBytes + 1];
    const size_t length = ReadPacket(request, sizeof(request));
    uint64_t token = 0;
    if (_packet_timed_out || !runtime_identity::DecodeRequest(request, length, token)) return false;
    runtime_identity::Snapshot snapshot;
    snapshot.status = _recovery_service ? runtime_identity::Status::Recovery
                                        : runtime_identity::Status::Configurator;
    snapshot.backend = static_cast<uint8_t>(COMMS_BACKEND_CONFIGURATOR);
    uint8_t response[runtime_identity::kResponseBytes];
    runtime_identity::EncodeResponse(token, snapshot, response);
    // Only command 10 uses the six context bytes as a release contract.
    // There is no selected row or requested profile in either service mode.
    response[18] = 2; // complete-set release contract, incompatible with internal builds
    response[19] = 3; // Ultimate ABI
    response[20] = 5; // management protocol
    response[21] = 1; // set envelope version
    runtime_identity::WriteLE(response + 22, 7, 2); // full replacement | L3/R3 | Breathe and Reactive
    return WriteProfilePacket(CMD_RUNTIME_IDENTITY, response, sizeof(response));
}

size_t ConfiguratorBackend::ReadPacket(uint8_t *buffer, size_t max_len) {
    size_t bytes_read = 0;
    _packet_timed_out = false;
    const uint32_t started = millis();
#if GLYPH_STRICT_HARDENING_CANDIDATE
    const uint32_t raw_start = _base_stream.RxConsumed();
    const uint32_t fetched_start = _base_stream.RxFetched();
    const uint32_t tasks_start = _base_stream.RxTaskPasses();
    _rx = {}; _rx.phase = 1;
    auto sample = [&]() {
        const uint32_t raw = _base_stream.RxConsumed() - raw_start;
        _rx.elapsed = millis() - started;
        if (raw != _rx.raw) _rx.last_progress = _rx.elapsed;
        _rx.raw = raw; _rx.decoded = bytes_read;
        _rx.fetched = _base_stream.RxFetched() - fetched_start;
        _rx.task_passes = _base_stream.RxTaskPasses() - tasks_start;
    };
    _rx.phase = 2;
#endif
    while (true) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
        sample();
#endif
        if (static_cast<uint32_t>(millis() - started) >= 5000u) {
            _packet_timed_out = true;
#if GLYPH_STRICT_HARDENING_CANDIDATE
            _rx.phase = 10; _rx.flags |= 2;
#endif
            _in.next();
            return 0;
        }
        if (!_in.available()) {
            delay(1);
            continue;
        }
        int result = _in.read();
        if (result == _in.EOF) continue;
        if (result == _in.EOP) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
            sample(); _rx.phase = 4; _rx.flags |= 1;
#endif
            break;
        }
        buffer[bytes_read++] = result;
        if (bytes_read >= max_len) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
            sample(); _rx.phase = 11; _rx.flags |= 4;
#endif
            _in.next();
            return bytes_read;
        }
    }
    _in.next();
    return bytes_read;
}

int ConfiguratorBackend::ReadByte() {
    if (!_base_stream.available()) {
        return -1;
    }
    return _in.read();
}

void ConfiguratorBackend::SkipToNextPacket() {
    _in.next();
}

bool ConfiguratorBackend::WritePacket(Command command_id, uint8_t *buffer, size_t len) {
    _out.write((uint8_t)command_id);
    for (size_t i = 0; i < len; i++) {
        _out.write(buffer[i]);
    }
    return _out.end();
}

bool ConfiguratorBackend::HandleGetDeviceInfo() {
    static const DeviceInfo device_info = {
        FIRMWARE_NAME,
        FIRMWARE_VERSION,
        DEVICE_NAME,
    };

    // Ensure device info encodes correctly.
    size_t size;
    if (!pb_get_encoded_size(&size, DeviceInfo_fields, &device_info)) {
        char errmsg[] = "Failed to encode device info";
        WritePacket(CMD_ERROR, (uint8_t *)errmsg, sizeof(errmsg));
        return false;
    }

    _out.write(CMD_SET_DEVICE_INFO);
    pb_ostream_t ostream = as_pb_ostream(_out);
    pb_encode(&ostream, DeviceInfo_fields, &device_info);
    return _out.end();
}

bool ConfiguratorBackend::HandleGetConfig() {
    if (!_recovery_storage_available || _recovery_config_invalid) {
        static const char error[] = "Config unavailable in recovery";
        return WritePacket(CMD_ERROR, (uint8_t *)error, sizeof(error));
    }
    if (!persistence.CheckSavedConfig()) {
        char errmsg[] = "Config file is invalid";
        WritePacket(CMD_ERROR, (uint8_t *)errmsg, sizeof(errmsg));
        return false;
    }

    // Write raw config data to output stream.
    _out.write(CMD_SET_CONFIG);
    persistence.LoadConfigRaw(_out, false);
    return _out.end();
}

static __attribute__((noinline)) void CaptureStoreCapacity(ProfileStore::CapacityInfo &capacity) {
    capacity = profile_store.Capacity();
}
namespace {
constexpr size_t kFrameLimit = 8192;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
union RequestOwner {
    ProfileStoreRequest legacy;
    glyph_package::EnvelopePhase package;
};
union ResponseOwner {
    ProfileStoreResponse legacy;
    PackageResponse package;
};
static_assert(sizeof(RequestOwner) == sizeof(ProfileStoreRequest), "request owner grew");
static_assert(sizeof(ResponseOwner) == sizeof(ProfileStoreResponse), "response owner grew");
#if defined(__arm__) || defined(__thumb__)
static_assert(sizeof(RequestOwner) == 2312 && sizeof(ResponseOwner) == 3032,
              "package owner target layout drift");
#endif
static RequestOwner request_owner = {ProfileStoreRequest_init_default};
static ResponseOwner response_owner = {ProfileStoreResponse_init_default};

#else
static ProfileStoreRequest request;
static ProfileStoreResponse response;
#endif
static uint8_t frame[kFrameLimit];
static ultimate_native::PayloadLease incoming_native;
static bool profile_received;
static bool dispatch_handled;

static ProfileStore::TransactionResult result;
static Persistence::LoadResult dispatch_loaded;
}
static __attribute__((always_inline)) inline void LoadStoreCandidate() {dispatch_loaded=persistence.LoadConfigChecked(ConfigWriteCandidate());}
static __attribute__((noinline)) bool InvalidProfileTicket(const ProfileStoreRequest &request) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
    const bool mutation=request.operation>=PROFILE_STORE_CREATE&&request.operation<=PROFILE_STORE_SET_MODE_REFERENCE;
    return request.fault_ticket&&(!mutation||request.protocol_version!=2||!kStrictHardeningCandidate);
#else
    return request.fault_kind||request.fault_operation||request.fault_phase||request.fault_result||request.fault_path_class||request.fault_skip||request.fault_clear||request.fault_ticket||request.liveness_trace;
#endif
}
static __attribute__((noinline)) void ReleaseIncomingProfile() {
    incoming_native.Release();
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    request_owner.legacy.profile.native_payload = {};
#endif
}
__attribute__((always_inline)) inline bool ConfiguratorBackend::HandleProfileStore() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
#endif
    dispatch_loaded=Persistence::LoadResult::Absent;
    incoming_native.Release();
    struct IncomingScope {
        ~IncomingScope() { ReleaseIncomingProfile(); }
    } incoming_scope;
    profile_received = false;
    const bool received = ReceiveProfileStore();
    if (!profile_received) return received;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if(request.include_authoring_metadata)return HandleRichProfileRead();
#endif
    {
        struct DispatchReset {
            ~DispatchReset() { dispatch_handled = false; dispatch_loaded=Persistence::LoadResult::Absent; }
        } dispatch_reset;
#if GLYPH_STRICT_HARDENING_CANDIDATE
        struct FaultScope { ~FaultScope(){ProfileStoreFaultControls::EndMutation();} } fault_scope;
#endif
        if(!PrepareProfileDispatch())return false;
        if (!DispatchProfileStore()) return false;
        if(request.operation==PROFILE_STORE_STATUS&&!InvalidProfileTicket(request)) {
            if(_recovery_storage_available&&!_recovery_config_invalid)LoadStoreCandidate();
            if(!CompleteStatusDispatch())return false;
        }
        if (!FinalizeProfileStore()) return false;
    } // original fault scope ends before response encoding/TX
    return RespondProfileStore();
}
__attribute__((noinline)) bool ConfiguratorBackend::ReceiveProfileStore() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
#endif
    const size_t length = ReadPacket(frame, sizeof(frame));
    if (_packet_timed_out) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
        _last_profile_rx = _rx;
        {
            // Reuse the abandoned frame storage; bounded metadata only.
            const int count = snprintf(reinterpret_cast<char *>(frame), 192,
                "Profile store frame timeout phase=%lu raw=%lu decoded=%lu elapsed_ms=%lu tasks=%lu last_ms=%lu fetched=%lu eop=0",
                (unsigned long)_rx.phase, (unsigned long)_rx.raw, (unsigned long)_rx.decoded,
                (unsigned long)_rx.elapsed, (unsigned long)_rx.task_passes,
                (unsigned long)_rx.last_progress, (unsigned long)_rx.fetched);
            return count > 0 && count < 192 && WriteProfilePacket(CMD_ERROR, frame, count);
        }
#endif
        static constexpr char timeout[] = "Profile store frame timeout";
        return WriteProfilePacket(CMD_ERROR, (const uint8_t *)timeout, sizeof(timeout) - 1);
    }
    if (length == sizeof(frame)) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
        _last_profile_rx = _rx;
#endif
        return WriteProfilePacket(CMD_ERROR, (const uint8_t *)"Profile store frame too large", 29);
    }
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    const auto route = glyph_package::RouteProtocol(frame, length);
    if (route != glyph_package::ProtocolRoute::Legacy) {
        static constexpr uint8_t unsupported[] = "Use complete set upload";
        return WriteProfilePacket(CMD_ERROR, unsupported, sizeof(unsupported)-1);
    }
#endif
    request = ProfileStoreRequest_init_default;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if(glyph_package::HasRichReadField(frame,length) && !glyph_package::ScanRichRead(frame,length))
        return WriteProfilePacket(CMD_ERROR,(const uint8_t *)"Invalid rich READ request",25);
#endif
    if (!ultimate_native::PrepareRequest(frame, length, request, incoming_native))
        return WriteProfilePacket(CMD_ERROR, (const uint8_t *)"Invalid profile store request", 29);
#if GLYPH_STRICT_HARDENING_CANDIDATE
    _rx.phase = 5; // record before decode, with no competing USB trace traffic
#endif
    static pb_istream_t input; input = pb_istream_from_buffer(frame, length);
    if (!pb_decode(&input, ProfileStoreRequest_fields, &request) || (request.protocol_version != 1 && request.protocol_version != 2)) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
        _rx.phase = 12; _rx.flags |= 8; _last_profile_rx = _rx;
#endif
        return WriteProfilePacket(CMD_ERROR, (const uint8_t *)"Invalid profile store request", 29);
    }
    if (request.protocol_version != 2 || request.has_profile ||
        (request.operation != PROFILE_STORE_STATUS && request.operation != PROFILE_STORE_LIST &&
         request.operation != PROFILE_STORE_READ && request.operation != PROFILE_STORE_INSPECT_HEALTH)) {
        static constexpr uint8_t unsupported[] = "Read operations only";
        return WriteProfilePacket(CMD_ERROR, unsupported, sizeof(unsupported)-1);
    }
    request.profile.native_payload = {};
    if (!TraceProfileStage(request, 1)) return false; // decoded; before Config CRC
    profile_received = true;
    return true;
}
#include "WholeSet.inc"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
// No normal dispatch, prior-record substitution, mutation reconciliation or
// telemetry enters the explicitly guarded rich observation.
__attribute__((noinline)) bool ConfiguratorBackend::PrepareRichProfileRead(ProfileStore::RichReadView &view) {
    auto &request=request_owner.legacy;auto &response=response_owner.legacy;
    response=ProfileStoreResponse_init_default;
    response.protocol_version=2;response.request_token=request.request_token;
    response.mutation_protocol_version=2;response.status=PROFILE_STORE_CONFLICT;
    response.store_generation=profile_store.Generation();response.store_incarnation=profile_store.Incarnation();
    response.profile_id=request.profile_id;response.profile_revision=request.expected_profile_revision;
    if(!_recovery_storage_available || _recovery_config_invalid || _reference_unknown || persistence.IsMutationFenced()) {
        response.status=PROFILE_STORE_IO_FAILURE;return false;
    }
    if(request.expected_store_generation!=profile_store.Generation() || request.expected_store_incarnation!=profile_store.Incarnation())return false;
    Persistence::PackageConfigFacts before;bool valid=false;
    auto &config=ConfigWriteCandidate();
    const auto observed=persistence.ObservePackageConfig(Persistence::PackageConfigFile::Current,config,before,valid);
    if(observed!=Persistence::LoadResult::Loaded || !valid) {
        response.status=observed==Persistence::LoadResult::StorageFailure?PROFILE_STORE_IO_FAILURE:PROFILE_STORE_INVALID;return false;
    }
    response.config_generation=before.crc;
    if(request.expected_config_generation!=before.crc)return false;
    const ProfileStore::Entry *entry=nullptr;
    for(size_t i=0;i<profile_store.Count();++i)if(profile_store.EntryAt(i)->id==request.profile_id)entry=profile_store.EntryAt(i);
    if(!entry || !entry->managed_format || entry->revision!=request.expected_profile_revision ||
       !entry->owned_row1 || entry->owned_row1>config.game_mode_configs_count)return false;
    const auto &row=config.game_mode_configs[entry->owned_row1-1];
    if(row.managed_format!=1 || row.mode_id!=MODE_ULTIMATE || row.ultimate_profile_id!=entry->id ||
       row.ultimate_profile_engine!=1 || row.rgb_config!=entry->owned_rgb1)return false;
    const auto read=profile_store.ReadRich(request.profile_id,uint32_t(request.expected_profile_revision),response.profile,view);
    if(read!=ProfileStore::Status::Ok) {
        response.status=read==ProfileStore::Status::Conflict?PROFILE_STORE_CONFLICT:
            read==ProfileStore::Status::ReadOnlyRecovery?PROFILE_STORE_IO_FAILURE:PROFILE_STORE_INVALID;
        return false;
    }
    if(!ultimate_native::ContextMatches(ultimate_native::CandidateView(),row)){response.status=PROFILE_STORE_INVALID;return false;}
    Persistence::PackageConfigFacts after;valid=false;
    const auto reobserved=persistence.ObservePackageConfig(Persistence::PackageConfigFile::Current,config,after,valid);
    if(reobserved!=Persistence::LoadResult::Loaded || !valid) {
        response.status=reobserved==Persistence::LoadResult::StorageFailure?PROFILE_STORE_IO_FAILURE:PROFILE_STORE_INVALID;return false;
    }
    if(before.crc!=after.crc || before.bytes!=after.bytes || std::memcmp(before.sha,after.sha,32) ||
       request.expected_store_generation!=profile_store.Generation() || request.expected_store_incarnation!=profile_store.Incarnation() ||
       entry->revision!=request.expected_profile_revision)return false;
    response.has_profile=true;response.status=PROFILE_STORE_OK;
    return true;
}
__attribute__((noinline)) bool ConfiguratorBackend::HandleRichProfileRead() {
    auto &response=response_owner.legacy;
    ProfileStore::RichReadView view;
    struct LeaseScope {
        ProfileStore::RichReadView &view;
        ~LeaseScope(){response_owner.legacy.profile.native_payload={};profile_store.ReleaseRichRead();view={};}
    } lease{view};
    const bool success=PrepareRichProfileRead(view);
    if(!success){response.has_profile=false;response.profile.native_payload={};view={};}
    auto output=pb_ostream_from_buffer(frame,3816);
    if(!pb_encode(&output,ProfileStoreResponse_fields,&response) ||
       (success&&!glyph_package::AppendRichReadTail(output,view.format,view.metadata,view.metadata_bytes,view.sha)))return false;
    return WriteProfilePacket(CMD_PROFILE_STORE,frame,output.bytes_written);
}
#endif
__attribute__((noinline)) bool ConfiguratorBackend::ReadStoreProfile() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
    auto &response = response_owner.legacy;
#endif
#if GLYPH_STRICT_HARDENING_CANDIDATE
    struct TraceContext { ConfiguratorBackend *backend; const ProfileStoreRequest *request; } context{this, &request};
    ProfileStoreReadTrace::Scope trace(kStrictHardeningCandidate && request.liveness_trace
        ? +[](void *opaque, uint32_t stage, uint32_t value) {
            auto &c = *static_cast<TraceContext *>(opaque);
            return c.backend->TraceProfileStage(*c.request, stage, value);
          } : nullptr, &context);
#endif
    uint32_t revision = 0;
    const auto status = profile_store.Read(request.profile_id, response.profile, &revision);
    response.has_profile = status == ProfileStore::Status::Ok || status == ProfileStore::Status::RecoveredPrevious;
    if (ProfileStoreReadTrace::Failed() || !TraceProfileStage(request, 19, response.has_profile)) return false;
    result = {status, request.profile_id, revision, profile_store.Generation()};
    return true;
}
__attribute__((noinline)) bool ConfiguratorBackend::PrepareProfileDispatch() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
    auto &response = response_owner.legacy;
#endif
    response = ProfileStoreResponse_init_default;
    response.protocol_version = request.protocol_version;
    response.mutation_protocol_version = 2;
    response.store_incarnation = _recovery_storage_available ? profile_store.Incarnation() : 0;
    response.request_token = request.request_token;
    response.store_generation = profile_store.Generation();
    const bool pulse = request.operation == PROFILE_STORE_LIVENESS;
    response.config_generation = pulse ? 0 : persistence.ConfigGeneration(_config);
    response.status = PROFILE_STORE_UNSUPPORTED;
    profile_store.ResetDiagnostic();
    result = {};
    dispatch_handled = false;
    if (!TraceProfileStage(request, 2)) return false; // CRC complete; before reconciliation

    return true;
}
__attribute__((noinline)) bool ConfiguratorBackend::CompleteStatusDispatch() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
    auto &response = response_owner.legacy;
#endif
        if (_recovery_storage_available && !_recovery_config_invalid) {
            Config &durable = ConfigWriteCandidate();
            if (dispatch_loaded == Persistence::LoadResult::Loaded) {
                if (durable.profile_reference_token > response.transaction_token_high_water)
                    response.transaction_token_high_water = durable.profile_reference_token;
                if (!package_ownership::SupportedLayout(durable)) {
                    response.mutation_feasible = false;
                    response.recovery_flags |= 1u << 20;
                }
            }
        }
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        // STATUS health requires the fresh selected current Config read to
        // complete. Cached startup health cannot hide a checked read failure.
        if(_recovery_storage_available && !_recovery_config_invalid &&
           dispatch_loaded!=Persistence::LoadResult::Loaded) {
            response.status=PROFILE_STORE_IO_FAILURE;
            response.mutation_feasible=false;
            if(response.diagnostic[0])strlcat(response.diagnostic,"; config.read_failed",sizeof(response.diagnostic));
            else strlcpy(response.diagnostic,"config.read_failed",sizeof(response.diagnostic));
        } else if(response.status==PROFILE_STORE_OK &&
                  persistence.SelectedConfig()!=Persistence::ConfigSelection::Current) {
            response.status=PROFILE_STORE_IO_FAILURE;
            response.mutation_feasible=false;
            strlcpy(response.diagnostic,"config.not_current",sizeof(response.diagnostic));
        }
        // Independent observations only; these bits grant no storage authority.
        if(persistence.IsConfigMutationFenced()) response.recovery_flags |= 1u << 21;
        if(PackageStorageFence::MutationFenced()) response.recovery_flags |= 1u << 22;
        if(!PackageStorageFence::Available()) response.recovery_flags |= 1u << 23;
        if(PackageStorageFence::StickyFenced()) response.recovery_flags |= 1u << 27;
        const auto classified=PackageStorageFence::ObservedClassification();
        if(classified==PackageStorageFence::Classification::Unclassified) response.recovery_flags |= 1u << 28;
        if(classified==PackageStorageFence::Classification::Unsupported) response.recovery_flags |= 1u << 29;
        if(classified==PackageStorageFence::Classification::Unresolved) response.recovery_flags |= 1u << 30;
        const auto selected=persistence.SelectedConfig();
        if(response.status!=PROFILE_STORE_OK && selected==Persistence::ConfigSelection::Current) response.recovery_flags |= 1u << 24;
        if(response.status!=PROFILE_STORE_OK && selected==Persistence::ConfigSelection::Prior) response.recovery_flags |= 1u << 25;
        if(response.status!=PROFILE_STORE_OK && selected==Persistence::ConfigSelection::Legacy) response.recovery_flags |= 1u << 26;
#endif
        if (!TraceProfileStage(request, 6)) return false; // Config complete; before diagnostics
#if GLYPH_STRICT_HARDENING_CANDIDATE
        const auto resources = ReadResourceDiagnostics();
        if (!TraceProfileStage(request, 7)) return false; // diagnostics complete
        response.core0_stack_min_free_bytes = resources.core0_stack_min_free_bytes;
        response.core1_stack_min_free_bytes = resources.core1_stack_min_free_bytes;
        response.heap_arena_peak_bytes = resources.heap_arena_peak_bytes;
        response.heap_arena_current_bytes = resources.heap_arena_current_bytes;
        response.heap_arena_capacity_bytes = resources.heap_arena_capacity_bytes;
        response.resource_diagnostics_enabled = resources.resource_diagnostics_enabled;
        response.strict_hardening_candidate = kStrictHardeningCandidate;
#endif
        dispatch_handled = true;
    return true;
}
__attribute__((noinline)) bool ConfiguratorBackend::DispatchProfileStore() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
    auto &response = response_owner.legacy;
#endif
    const bool pulse=request.operation==PROFILE_STORE_LIVENESS;
    const bool mutation=request.operation>=PROFILE_STORE_CREATE&&request.operation<=PROFILE_STORE_SET_MODE_REFERENCE;

    const bool ticket_invalid=InvalidProfileTicket(request);
    if (ticket_invalid) {
        response.status = PROFILE_STORE_INVALID;
        dispatch_handled = true;
    } else if (pulse) {
        response.status = kStrictHardeningCandidate && request.protocol_version == 2 ? PROFILE_STORE_OK : PROFILE_STORE_UNSUPPORTED;
#if GLYPH_STRICT_HARDENING_CANDIDATE
        response.strict_hardening_candidate = kStrictHardeningCandidate;
        if (kStrictHardeningCandidate) {
            response.rx_phase = _last_profile_rx.phase;
            response.rx_raw_bytes = _last_profile_rx.raw;
            response.rx_decoded_bytes = _last_profile_rx.decoded;
            response.rx_elapsed_ms = _last_profile_rx.elapsed;
            response.rx_task_passes = _last_profile_rx.task_passes;
            response.rx_last_progress_ms = _last_profile_rx.last_progress;
            response.rx_fetched_bytes = _last_profile_rx.fetched;
            response.rx_flags = _last_profile_rx.flags;
        }
#endif
        dispatch_handled = true;
#if !GLYPH_STRICT_HARDENING_CANDIDATE
    } else if (request.operation == PROFILE_STORE_ARM_STORAGE_FAULT) {
        response.status = PROFILE_STORE_UNSUPPORTED;
        dispatch_handled = true;
#endif
    } else if (mutation && request.protocol_version != 2) {
        response.status = PROFILE_STORE_UNSUPPORTED;
        dispatch_handled = true;
    } else if (request.operation == PROFILE_STORE_STATUS) {
        response.status = _recovery_storage_available && profile_store.IsReady() &&
            !profile_store.IsReadOnlyRecovery() && !_recovery_config_invalid &&
            !persistence.IsMutationFenced() && !_reference_unknown &&
            !profile_store.IsTransactionUncertain() ? PROFILE_STORE_OK : PROFILE_STORE_IO_FAILURE;
        if (!_recovery_storage_available) strlcpy(response.diagnostic, "filesystem.unavailable", sizeof(response.diagnostic));
        else if (_recovery_config_invalid) strlcpy(response.diagnostic, "config.invalid", sizeof(response.diagnostic));
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        else if (_reference_unknown) strlcpy(response.diagnostic, "config.reference_unknown", sizeof(response.diagnostic));
        else if (persistence.IsConfigMutationFenced()) strlcpy(response.diagnostic, "config.local_fence", sizeof(response.diagnostic));
        else if (PackageStorageFence::MutationFenced()) {
            strlcpy(response.diagnostic, "package: ", sizeof(response.diagnostic));
            strlcat(response.diagnostic, profile_store.FenceDiagnostic(), sizeof(response.diagnostic));
        }
#else
        else if (persistence.IsMutationFenced() || _reference_unknown) strlcpy(response.diagnostic, "config.commit_unknown", sizeof(response.diagnostic));
#endif
        else if (profile_store.IsTransactionUncertain()) strlcpy(response.diagnostic, "directory.commit_unknown", sizeof(response.diagnostic));
        else if (profile_store.MigrationPending()) strlcpy(response.diagnostic, "migration.fenced", sizeof(response.diagnostic));
        else if (profile_store.IsReadOnlyRecovery()) strlcpy(response.diagnostic, "directory.recovery", sizeof(response.diagnostic));
        if (_recovery_storage_available) {
            if (!TraceProfileStage(request, 3)) return false; // before filesystem capacity
            static ProfileStore::CapacityInfo capacity; CaptureStoreCapacity(capacity);
            if (!TraceProfileStage(request, 4)) return false; // capacity complete
            response.filesystem_total_bytes = capacity.total_bytes;
            response.filesystem_used_bytes = capacity.used_bytes;
            response.filesystem_free_bytes = capacity.free_bytes;
            response.filesystem_block_bytes = capacity.block_size;
            response.filesystem_program_bytes = capacity.page_size;
            response.reserved_bytes = capacity.reserve_bytes;
            response.protected_bytes = capacity.protected_bytes;
            response.staging_bytes = capacity.staging_bytes;
            response.admissible_profiles = capacity.admissible_profiles;
            response.mutation_feasible = capacity.mutation_feasible && !_recovery_service && !_recovery_config_invalid &&
                !_reference_unknown && !persistence.IsMutationFenced();
        }
        response.transaction_token_high_water = profile_store.LastTransactionToken();
        if(_recovery_storage_available&&!_recovery_config_invalid&&!TraceProfileStage(request,5))return false;
        return true;

    } else if (!_recovery_storage_available) {
        result.status = ProfileStore::Status::IoFailure;
        strlcpy(response.diagnostic, "filesystem.unavailable", sizeof(response.diagnostic));
    } else if (request.operation == PROFILE_STORE_ARM_STORAGE_FAULT) {
#if GLYPH_STRICT_HARDENING_CANDIDATE
        if (!kStrictHardeningCandidate || request.protocol_version != 2)
            response.status = PROFILE_STORE_UNSUPPORTED;
        else if (_recovery_service) response.status = PROFILE_STORE_IO_FAILURE;
        else response.status = ProfileStoreFaultControls::Arm(request.fault_kind,request.fault_operation,
            request.fault_phase,request.fault_result,request.fault_path_class,request.fault_skip,request.fault_clear)
                ? PROFILE_STORE_OK : PROFILE_STORE_INVALID;
#else
        response.status = PROFILE_STORE_UNSUPPORTED;
#endif
        dispatch_handled = true;
    } else if (request.operation == PROFILE_STORE_LIST) {
        const size_t cursor = request.page_cursor;
        const size_t count = request.page_size == 0 ? 8 : request.page_size;
        if (!profile_store.IsReady()) response.status = PROFILE_STORE_IO_FAILURE;
        else if (count > 8 || cursor > profile_store.Count()) response.status = PROFILE_STORE_INVALID;
        else {
            const size_t end = cursor + count < profile_store.Count() ? cursor + count : profile_store.Count();
            for (size_t i = cursor; i < end; ++i) {
                const ProfileStore::Entry *entry = profile_store.EntryAt(i);
                ProfileStoreEntry &out = response.entries[response.entries_count++];
                out.profile_id = entry->id; out.revision = entry->revision; out.display_rank = entry->rank;
                out.payload_version = entry->payload_version;
                strlcpy(out.name, entry->name, sizeof(out.name));
                // Zero means uninspected. Enumeration never reads payloads.
            }
            response.next_page_cursor = end < profile_store.Count() ? end : 0;
            response.status = PROFILE_STORE_OK;
        }
        dispatch_handled = true;
    } else if (request.operation == PROFILE_STORE_INSPECT_HEALTH) {
        response.profile_id = request.profile_id;
        response.profile_health = static_cast<uint32_t>(profile_store.Health(request.profile_id)) + 1;
        response.status = PROFILE_STORE_OK;
        dispatch_handled = true;
    } else if (request.operation == PROFILE_STORE_READ) {
        if (!ReadStoreProfile()) return false;
    } else {
        response.status = PROFILE_STORE_UNSUPPORTED;
        dispatch_handled = true;
    }
    return true;
}

__attribute__((noinline)) bool ConfiguratorBackend::FinalizeProfileStore() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &response = response_owner.legacy;
#endif
    if (!dispatch_handled) {
        response.profile_id = result.id;
        response.profile_revision = result.revision;
        response.store_generation = result.status == ProfileStore::Status::Ok ? result.generation : profile_store.Generation();
        response.config_generation = persistence.ConfigGeneration(_config);
        switch (result.status) {
            case ProfileStore::Status::Ok:
            case ProfileStore::Status::RecoveredPrevious: response.status = PROFILE_STORE_OK; break;
            case ProfileStore::Status::NotFound: response.status = PROFILE_STORE_NOT_FOUND; break;
            case ProfileStore::Status::Referenced: response.status = PROFILE_STORE_REFERENCED; break;
            case ProfileStore::Status::Conflict: response.status = PROFILE_STORE_CONFLICT; break;
            case ProfileStore::Status::Full: response.status = PROFILE_STORE_FULL; break;
            case ProfileStore::Status::Aborted: response.status = PROFILE_STORE_TRANSACTION_ABORTED; break;
            case ProfileStore::Status::UnknownOutcome: response.status = PROFILE_STORE_COMMIT_UNKNOWN; break;
            case ProfileStore::Status::IoFailure:
            case ProfileStore::Status::ReadOnlyRecovery:
            case ProfileStore::Status::MigrationFenced: response.status = PROFILE_STORE_IO_FAILURE; break;
            default: response.status = PROFILE_STORE_INVALID; break;
        }
        if (!response.diagnostic[0] && (response.status == PROFILE_STORE_IO_FAILURE || response.status == PROFILE_STORE_COMMIT_UNKNOWN))
            strlcpy(response.diagnostic, profile_store.LastDiagnostic(), sizeof(response.diagnostic));
    }
#if GLYPH_STRICT_HARDENING_CANDIDATE
    ProfileStoreFaultControls::EndMutation();
    response.storage_fault_ticket = ProfileStoreFaultControls::Current().ticket;
    response.storage_fault_pending = ProfileStoreFaultControls::Current().pending;
    response.fault_control_version = kStrictHardeningCandidate ? 2 : 0;
    response.storage_fault_capable = kStrictHardeningCandidate;
    response.storage_fault_armed = ProfileStoreFaultControls::Current().armed;
    response.storage_fault_triggered = ProfileStoreFaultControls::Current().triggered;
    response.storage_fault_operation = ProfileStoreFaultControls::Current().operation;
#endif
    response.recovery_flags |= _recovery_storage_available ? profile_store.HealthFlags() : 0;
    // Bits 16+ are the Configurator layer; store flags occupy the low 16 bits.
    if (_recovery_config_invalid) response.recovery_flags |= 1u << 16;
    if (_recovery_service) response.recovery_flags |= 1u << 19;
    if (!_recovery_storage_available) response.recovery_flags |= 1u << 17;
    if (_reference_unknown || persistence.IsMutationFenced()) response.recovery_flags |= 1u << 18;
    return true;
}
__attribute__((noinline)) bool ConfiguratorBackend::RespondProfileStore() {
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    auto &request = request_owner.legacy;
    auto &response = response_owner.legacy;
#endif
    // Release the borrowed immutable RX bytes after all identity/transaction
    // work, before response encoding reuses that same frame. READ leases use
    // the separate record wire and remain synchronous through this encode.
    incoming_native.Release();
    request.profile.native_payload = {};
    // The request is decoded into owned static fields before reusing frame.
    // Encoding and transport are separate bounded stages, with no FS frames
    // alive during either stage.
    if (!TraceProfileStage(request, 8)) return false; // before bounded protobuf encode
    static pb_ostream_t output; output = pb_ostream_from_buffer(frame, sizeof(frame));
    if (!pb_encode(&output, ProfileStoreResponse_fields, &response)) {
        return false;
    }
    if (!TraceProfileStage(request, 9, output.bytes_written)) return false;
    const bool traceRead = kStrictHardeningCandidate && request.liveness_trace && request.operation == PROFILE_STORE_READ;
    if (traceRead && !TraceProfileStage(request, 20, output.bytes_written)) return false;
    size_t accepted = 0; bool flushRequested = false;
    const bool sent = WriteProfilePacket(CMD_PROFILE_STORE, frame, output.bytes_written, &accepted, &flushRequested);
    // Never interleave diagnostic frames inside a COBS response. These trailing
    // observations describe that attempt; a failed prefix is delimited first.
    if (traceRead) {
        if (!TraceProfileStage(request, 21, accepted)) return false;
        if (!TraceProfileStage(request, 22, flushRequested)) return false;
        // Completed means FIFO submitted to endpoint, not host ACK observed.
        if (!TraceProfileStage(request, 23, sent)) return false;
        if (!TraceProfileStage(request, sent ? 24 : 25, accepted)) return false;
    }
    return sent;
}

// Error formatting scratch must not remain live during unrelated storage commands.
__attribute__((noinline)) bool ConfiguratorBackend::HandleUnknownCommand(Command command) {
    char errmsg[50];
    size_t errmsg_len =
        snprintf(errmsg, sizeof(errmsg), "Unknown command ID: %d", (uint8_t)command);
    return WritePacket(CMD_ERROR, (uint8_t *)errmsg, errmsg_len);
}
