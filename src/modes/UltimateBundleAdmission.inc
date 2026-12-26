// Every displacement below is established by the ABI3 length pass.
namespace {
constexpr uint8_t kMenuInput = 49;
constexpr unsigned kBundleHeader = 104;

bool BundleToken(uint16_t token, unsigned available, unsigned menu_target = kMenuInput) {
    if (!token || token == kTrue) return true;
    const unsigned id = token & 0x0fff;
    switch (token >> 12) {
        case 0: return id && id <= 60 && id != kMenuInput;
        case 1: return id && id <= 60 && id != kMenuInput && id != menu_target;
        case 3: return id && id <= available;
        default: return false;
    }
}

bool BundlePoolOrdered(const uint8_t *pool, unsigned count, unsigned stride) {
    for (unsigned i = 1; i < count; ++i, pool += stride)
        if (std::memcmp(pool, pool + stride, stride) >= 0) return false;
    return true;
}

bool BundleLayout(const uint8_t *b, size_t n, PreparedView &v) {
    const unsigned predicates = b[10], groups = b[11], overrides = b[12], bundles = b[13];
    const unsigned maps = b[15], points = b[16], effects = b[17], triggers = b[18];
    const unsigned tokens = Read16(b + 24);
    if (predicates > 96 || groups > 59 || overrides > 128 || bundles > 187 || b[14] > 16 ||
        maps > 128 || points > 128 || effects < 2 || effects > 128 || triggers > 32 ||
        b[19] > 7 || tokens > 768 || Read16(b + 26) || !Zero(b + 98, 6)) return false;
    for (unsigned axis = 0; axis < 4; ++axis)
        if (b[20 + axis] > 5) return false;

    const unsigned bundles_at = kBundleHeader + 2 * (predicates + tokens);
    const unsigned groups_at = bundles_at + bundles * 4;
    const unsigned overrides_at = groups_at + groups * 3;
    const unsigned maps_at = overrides_at + overrides * 2;
    const unsigned effects_at = maps_at + maps * 18 + points * 2;
    const unsigned triggers_at = effects_at + effects * 12;
    if (triggers_at + 5 * triggers != n) return false;

    v.body = b;
    v.body_length = n;
    v.condition_count = predicates;
    v.source_offset = bundles_at;
    v.rule_offset = groups_at;
    v.binding_offset = overrides_at;
    v.table_offset = maps_at;
    v.effect_offset = effects_at;
    v.mask_offset = triggers_at;
    v.effect_count = effects;
    v.dpad_flags = b[19];
    v.ls_digital_gate = Read16(b + 92);
    v.rs_digital_gate = Read16(b + 94);
    v.dpad_gate = Read16(b + 96);
    return true;
}

bool BundlePredicates(PreparedView &v) {
    const uint8_t *b = v.body;
    unsigned offset = kBundleHeader + 2 * v.condition_count;
    for (unsigned i = 0; i < v.condition_count; ++i) {
        const unsigned descriptor = Read16(b + kBundleHeader + 2 * i);
        const unsigned all = descriptor & 3, any = (descriptor >> 2) & 7, none = (descriptor >> 5) & 15;
        if ((descriptor >> 9) || all > 2 || any > 4 || none > 9) return false;
        const unsigned end = offset + 2 * (all + any + none);
        if (end > v.source_offset) return false;
        v.condition_token_offsets[i] = offset;
        v.all_counts[i] = all;
        v.any_counts[i] = any;
        v.none_counts[i] = none;
        for (; offset < end; offset += 2)
            if (!BundleToken(Read16(b + offset), i)) return false;
    }
    return offset == v.source_offset;
}

bool BundleGroups(const PreparedView &v) {
    const uint8_t *b = v.body;
    const uint8_t *pool = b + v.source_offset;
    if (!BundlePoolOrdered(pool, b[13], 4)) return false;
    for (unsigned i = 0; i < b[13]; ++i, pool += 4) {
        if ((pool[0] & (pool[0] >> 1) & 0x55) || Read16(pool + 1) > 0x3fff ||
            pool[3] > b[14]) return false;
    }
    unsigned previous = 0, used = 0;
    const uint8_t *group = b + v.rule_offset;
    const uint8_t *alternative = b + v.binding_offset;
    for (unsigned i = 0; i < b[11]; ++i, group += 3) {
        const unsigned id = group[0], count = group[2];
        if (id <= previous || id > 60 || id == kMenuInput || group[1] >= b[13] ||
            count > 8 || used + count > b[12]) return false;
        for (unsigned j = 0; j < count; ++j) {
            if (alternative[2*j] >= v.condition_count || alternative[2*j+1] >= b[13]) return false;
            for (unsigned k = 0; k < j; ++k)
                if (alternative[2*k] == alternative[2*j]) return false;
        }
        previous = id;
        used += count;
        alternative += 2 * count;
    }
    return used == b[12];
}

bool BundleEffects(const PreparedView &v) {
    const uint8_t *b = v.body, *maps = b + v.table_offset;
    if (!BundlePoolOrdered(maps, b[15], 18) ||
        !BundlePoolOrdered(maps + 18*b[15], b[16], 2)) return false;
    const unsigned allowed_mods = (uint32_t{1} << b[14]) - 1;
    unsigned fallbacks = 0;
    int previous = -1;
    const uint8_t *effect = b + v.effect_offset;
    for (unsigned i = 0; i < b[17]; ++i, effect += 12) {
        const int key = effect[0]*256 + effect[1];
        const unsigned required = Read16(effect+4), forbidden = Read16(effect+6);
        const unsigned selectors = effect[9], need_axes = effect[10], empty_axes = effect[11];
        const bool fixed = selectors & 16, skip = selectors & 32;
        if (effect[0] > 1 || key <= previous || !BundleToken(Read16(effect+2), v.condition_count) ||
            ((required | forbidden) & ~allowed_mods) || (required & forbidden) ||
            ((need_axes | empty_axes) > 15) || (need_axes & empty_axes) || selectors > 63 ||
            (selectors & 3) == 3 || ((selectors >> 2) & 3) == 3 || (fixed && (selectors & 15)) ||
            (skip && effect[0] != 0) || effect[8] >= (fixed ? b[16] : b[15])) return false;
        if (effect[1] == 255) {
            if (Read16(effect+2) != kTrue || required || forbidden || need_axes || empty_axes || skip)
                return false;
            fallbacks |= 1u << effect[0];
        }
        previous = key;
    }
    previous = -1;
    const uint8_t *trigger = b + v.mask_offset;
    for (unsigned i = 0; i < b[18]; ++i, trigger += 5) {
        const int key = trigger[0]*256 + trigger[1];
        if (trigger[0] > 1 || key <= previous || !BundleToken(Read16(trigger+2), v.condition_count))
            return false;
        previous = key;
    }
    return fallbacks == 3 && BundleToken(v.ls_digital_gate, v.condition_count) &&
        BundleToken(v.rs_digital_gate, v.condition_count) && BundleToken(v.dpad_gate, v.condition_count);
}

// The context digest binds ordered remaps. A remap of the menu source must
// additionally be excluded wherever directly consumed, including output gates.
bool BundleContext(const PreparedView &v, const GameModeConfig &row) {
    if (row.socd_pairs_count) return false;
    unsigned target = kMenuInput;
    for (unsigned i = 0; i < row.button_remapping_count; ++i) {
        if (row.button_remapping[i].physical_button == kMenuInput) {
            target = row.button_remapping[i].activates;
            break;
        }
    }
    if (!target || target == kMenuInput) return true;
    const unsigned forbidden = 0x1000 + target;
    const uint8_t *b = v.body;
    for (unsigned offset = kBundleHeader + 2*v.condition_count; offset < v.source_offset; offset += 2)
        if (Read16(b + offset) == forbidden) return false;
    for (unsigned i = 0; i < b[17]; ++i)
        if (Read16(b + v.effect_offset + 12*i + 2) == forbidden) return false;
    for (unsigned i = 0; i < b[18]; ++i)
        if (Read16(b + v.mask_offset + 5*i + 2) == forbidden) return false;
    return v.ls_digital_gate != forbidden && v.rs_digital_gate != forbidden && v.dpad_gate != forbidden;
}

__attribute__((noinline)) bool PrepareBundle(const uint8_t *b, size_t n, uint32_t generation, PreparedView &v) {
    if (n < kBundleHeader || !BundleLayout(b, n, v) || !BundlePredicates(v) ||
        !BundleGroups(v) || !BundleEffects(v)) return false;
    v.engine_abi = kBundleAbi;
    v.generation = generation;
    return true;
}

// Hash after the structural walk returns. The storage classifier's stack
// must never hold both the section-validation locals and the SHA transform.
__attribute__((noinline)) bool BundleDigestMatches(PreparedView &v) {
    const uint8_t *b = v.body;
    static constexpr char domain[] = "Glyph.Native.Program.v3";
    Sha256 &hash = ScratchHash();
    hash.Update(domain, sizeof(domain));
    hash.Update(b, 60);
    hash.Update(b + 92, v.body_length - 92);
    hash.Final(v.body_digest);
    return !std::memcmp(v.body_digest, b + 60, 32);
}
} // namespace
