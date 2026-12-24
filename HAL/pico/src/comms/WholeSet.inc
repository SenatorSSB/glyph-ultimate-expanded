// Expanded serial contract 2. One synchronous Configurator owns the transfer.
// Hash the complete ordered sequence, independent of the current device state,
// so an interrupted upload can be recognized after a cold restart.
namespace {
struct WholeTransfer {
    uint64_t token = 0;
    uint16_t itemSize = 0;
    uint8_t count = 0, next = 0;
    Sha256 content;
};
static WholeTransfer transfer;

static __attribute__((noinline)) bool CheckedSetFrame(size_t n) {
    if (n < 45 || n >= sizeof(frame) || frame[0] != 'G' || frame[1] != 'S' || frame[2] != 1)
        return false;
    Sha256 hash;
    uint8_t digest[32];
    hash.Update(frame, n - sizeof(digest));
    hash.Final(digest);
    return !std::memcmp(digest, frame + n - sizeof(digest), sizeof(digest));
}

static __attribute__((noinline)) bool SetMatchesToken() {
    uint8_t digest[32];
    transfer.content.Final(digest);
    return (runtime_identity::ReadLE(digest, 8) & 0x3fffffffffffffffULL) + 1 == transfer.token;
}
}

// Keep guard temporaries off the deep LittleFS call paths.
__attribute__((noinline)) bool ConfiguratorBackend::CanBeginWholeSet(uint64_t token) {
    const auto *body = frame+13;
    const auto inc = runtime_identity::ReadLE(body+1, 4);
    const auto gen = runtime_identity::ReadLE(body+5, 4);
    const auto crc = runtime_identity::ReadLE(body+9, 4);
    const bool current = !body[0] && !_recovery_service && !_recovery_config_invalid &&
        inc && inc == profile_store.Incarnation() && gen && gen == profile_store.Generation() &&
        crc == persistence.ConfigGeneration(_config) && !persistence.IsMutationFenced();
    uint64_t interrupted = 0;
    const bool retry = body[0] == 1 && _recovery_service && !inc && !gen && !crc &&
        profile_store.WholeSetRetry(interrupted) && interrupted == token;
    return _recovery_storage_available && (current || retry);
}

// Decode and hash before entering file operations. Only the shared transfer
// and receive buffer are live during the deepest storage calls.
__attribute__((noinline)) ConfiguratorBackend::SetStep ConfiguratorBackend::PrepareSetStep() {
    const size_t n = ReadPacket(frame, sizeof(frame));
    if (_packet_timed_out || !CheckedSetFrame(n)) return SetStep::Malformed;
    const uint8_t op = frame[3], index = frame[12];
    const uint64_t token = runtime_identity::ReadLE(frame+4, 8);
    const auto *body = frame+13;
    const size_t size = n-45;
    if (op == 1 && size == 17 && token && index && index <= 30 && !profile_store.WholeSetActive()) {
        if (!CanBeginWholeSet(token)) return SetStep::Conflict;
        ::new (&transfer) WholeTransfer{};
        transfer.token = token;
        transfer.count = index;
        transfer.content.Update(&index, 1);
        transfer.content.Update(body+13, 4);
        return SetStep::Begin;
    }
    if (!token || token != transfer.token || !profile_store.WholeSetActive()) return SetStep::Invalid;
    if (op == 2 && size && size <= 4865 && index == transfer.next && index < transfer.count) {
        uint8_t length[2] = {uint8_t(size), uint8_t(size >> 8)};
        transfer.content.Update(length, 2);
        transfer.content.Update(body, size);
        transfer.itemSize = size;
        return SetStep::Item;
    }
    if (op == 3 && !size && index == transfer.count && index == transfer.next) {
        const bool valid = SetMatchesToken();
        transfer.token = 0;
        if (valid) return SetStep::Finish;
    }
    return SetStep::Invalid;
}

__attribute__((noinline)) bool ConfiguratorBackend::HandleWholeSet() {
    using Status = ProfileStore::Status;
    Status result = Status::Invalid;
    switch (PrepareSetStep()) {
        case SetStep::Malformed: {
            static constexpr uint8_t error[] = "Invalid whole set frame";
            return WriteProfilePacket(CMD_ERROR, error, sizeof(error)-1);
        }
        case SetStep::Invalid: break;
        case SetStep::Conflict: result = Status::Conflict; break;
        case SetStep::Begin:
            result = profile_store.BeginWholeSet(transfer.count, frame+26, transfer.token);
            if (result != Status::Ok) transfer.token = 0;
            break;
        case SetStep::Item:
            result = profile_store.AppendWholeSet(transfer.next, frame+13, transfer.itemSize);
            if (result == Status::Ok) ++transfer.next;
            else transfer.token = 0;
            break;
        case SetStep::Finish:
            result = profile_store.FinishWholeSet();
            if (result == Status::Ok) {
                _recovery_service = _recovery_config_invalid = false;
                _package_reboot_pending = true;
            }
            break;
    }
    // A reply only acknowledges this step. The host checks a fresh complete READ.
    frame[13] = static_cast<uint8_t>(result);
    return WriteProfilePacket(CMD_PROFILE_STORE_WIDE, frame, 14);
}
