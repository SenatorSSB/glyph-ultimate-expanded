#include "modes/UltimateNativeProfile.hpp"
#include "core/Sha256.hpp"
#include <pb_decode.h>
#include <pb_encode.h>
#include <cstring>
#include <new>

namespace ultimate_native {
uint16_t Read16(const uint8_t *p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
namespace {
CandidateWorkspace candidate;
PayloadLease candidate_lease;
// Admission, initialization and identity observation are synchronous core0
// operations. This one bounded SHA context is reset in place, never nested or
// used in polling/interrupts; the existing SHA primitive remains unchanged.
Sha256 &ScratchHash() {
    alignas(Sha256) static uint8_t storage[sizeof(Sha256)];
    return *::new (storage) Sha256(); // placement construction; no allocation
}
__attribute__((noinline)) void BodyDigest(const uint8_t *b, size_t n, uint8_t digest[32]) {
    Sha256 &hash=ScratchHash(); hash.Update(b,n); hash.Final(digest);
}
bool Zero(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) if (p[i]) return false; return true; }
bool Encode(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    const auto *lease = static_cast<const PayloadLease *>(*arg);
    return lease && lease->live && lease->bytes && lease->size <= kBodyMax &&
        pb_encode_tag_for_field(stream, field) && pb_encode_string(stream, lease->bytes, lease->size);
}
bool Decode(pb_istream_t *stream, const pb_field_t *, void **arg) {
    auto *lease = static_cast<PayloadLease *>(*arg);
    // The prior presence scan establishes the precise immutable slice. Consume
    // and compare synchronously, without deriving ownership from stream.state.
    if (!lease || !lease->live || stream->bytes_left != lease->size) return false;
    uint8_t bytes[32]; size_t offset = 0;
    while (stream->bytes_left) {
        const size_t n = stream->bytes_left < sizeof(bytes) ? stream->bytes_left : sizeof(bytes);
        if (!pb_read(stream, bytes, n) || std::memcmp(bytes, lease->bytes + offset, n)) return false;
        offset += n;
    }
    return true;
}
struct Cursor {
    const uint8_t *p; size_t n;
    bool Var(uint32_t &v) {
        v = 0;
        for (unsigned i = 0; i < 5; ++i) {
            if (!n) return false;
            uint8_t b = *p++; --n;
            if (i == 4 && b > 15) return false;
            v |= uint32_t(b & 127) << (7*i);
            if (!(b & 128)) return true;
        }
        return false;
    }
    bool Field(uint32_t &tag, uint8_t &wire, const uint8_t *&value, size_t &size, uint32_t &scalar) {
        uint32_t key;
        if (!Var(key) || !(tag = key >> 3)) return false;
        wire = key & 7; value = p; scalar = 0; size = 0;
        if (wire == 0) { // unknown/request uint64 fields remain legal
            for (unsigned i=0; i<10; ++i) {
                if (!n) return false;
                uint8_t b=*p++; --n;
                if (i==9 && b>1) return false;
                if (i<5) scalar |= uint32_t(b&127) << (7*i);
                if (!(b&128)) return true;
            }
            return false;
        }
        if (wire == 2) { uint32_t length; if (!Var(length)) return false; size = length; }
        else if (wire == 1) size = 8;
        else if (wire == 5) size = 4;
        else return false;
        if (size > n) return false;
        value=p; p+=size; n-=size; return true;
    }
};
bool ScanProfile(const uint8_t *bytes, size_t size, PayloadLease &lease) {
    lease.Release(); Cursor c{bytes,size}; uint32_t schema=0; uint8_t schema_count=0; bool native=false, legacy=false, unknown=false;
    while(c.n) {
        uint32_t tag,v; uint8_t wire; const uint8_t *data; size_t n;
        if(!c.Field(tag,wire,data,n,v)) return false;
        if(tag==1) { if(wire!=0) return false; schema=v;if(schema_count<2) ++schema_count; }
        if(tag>=2 && tag<=7) legacy=true;
        if(tag==8) {
            if(wire!=2 || native || !n || n>kBodyMax) return false;
            lease.bytes=data;lease.size=n;native=true;
        }
        // Schema 5 is closed. Legacy unknown fields retain prior protobuf behavior.
        if(tag>8) unknown=true;
    }
    if(schema==kSchema) { if(!native || legacy || unknown || schema_count!=1) return false; lease.live=true; return true; }
    lease.Release(); return !native;
}
}
#include "UltimateBundleAdmission.inc"
bool Prepare(const uint8_t *b, size_t n, uint32_t generation, PreparedView &v) {
    v.valid=false;v.published=false;v.owner=nullptr;
    if (!b || n<10 || n>kBodyMax || std::memcmp(b,"GNP5",4) || Read16(b+8)!=n) return false;
    if (Read16(b+4) != kBundleEncoding || Read16(b+6) != kBundleAbi) return false;
    if (!PrepareBundle(b,n,generation,v) || !BundleDigestMatches(v)) return false;
    BodyDigest(b,n,v.body_digest);v.valid=true;return true;
}
bool CopyProgram(const PreparedView &source, OwnedProgram &out, uint32_t generation, bool publish) {
    if(!source.valid || !source.body || source.body_length>kBodyMax) return false;
    std::memmove(out.body,source.body,source.body_length);out.view=source;
    out.view.body=out.body;out.view.generation=generation;out.view.owner=&out;out.view.published=publish;return true;
}
bool ContextDigest(const GameModeConfig &c, uint8_t digest[32]) {
    if(c.mode_id!=MODE_ULTIMATE || c.button_remapping_count>sizeof(c.button_remapping)/sizeof(c.button_remapping[0]) ||
       c.socd_pairs_count>sizeof(c.socd_pairs)/sizeof(c.socd_pairs[0])) return false;
    Sha256 &h=ScratchHash();static constexpr char domain[]="Glyph.Native.Preprocess.v1";h.Update(domain,sizeof(domain));
    uint8_t v[3]={uint8_t(c.mode_id),uint8_t(uint16_t(c.mode_id)>>8),uint8_t(c.button_remapping_count)};h.Update(v,3);
    for(size_t i=0;i<c.button_remapping_count;++i) {
        const auto &r=c.button_remapping[i];
        if(r.physical_button<1 || r.physical_button>60 || uint32_t(r.activates)>60) return false;
        v[0]=r.physical_button;v[1]=r.activates;h.Update(v,2);
    }
    v[0]=c.socd_pairs_count;h.Update(v,1);
    for(size_t i=0;i<c.socd_pairs_count;++i) {
        const auto &s=c.socd_pairs[i];
        if(s.button_dir1<1 || s.button_dir1>60 || s.button_dir2<1 || s.button_dir2>60 || uint32_t(s.socd_type)>5) return false;
        v[0]=s.button_dir1;v[1]=s.button_dir2;v[2]=s.socd_type;h.Update(v,3);
    }
    h.Final(digest);return true;
}
bool IsOwnedView(const PreparedView &v) {
    return v.valid && v.owner && &v.owner->view == &v && v.body == v.owner->body && v.generation;
}
bool ContextMatches(const PreparedView &v, const GameModeConfig &c) {
    uint8_t digest[32];
    return v.valid && v.engine_abi == kBundleAbi && ContextDigest(c,digest) &&
        !std::memcmp(digest,v.body+28,32) && BundleContext(v,c);
}
const PayloadLease *Lease(const UltimateProfile &p) { return p.native_payload.funcs.encode==Encode?static_cast<const PayloadLease *>(p.native_payload.arg):nullptr; }
void Bind(UltimateProfile &p,PayloadLease &l) { p.native_payload.funcs.encode=Encode;p.native_payload.arg=&l; }
bool BindOwned(UltimateProfile &p,const OwnedProgram &o,PayloadLease &l) {
    l.Release();if(!o.view.valid || o.view.body!=o.body) return false;
    l.bytes=o.body;l.size=o.view.body_length;l.live=true;Bind(p,l);return true;
}
bool ValidProfile(const UltimateProfile &p) {
    if(p.schema_version!=kSchema || p.tables_count || p.roles_count || p.routing_slots_count || p.default_table_id || p.table_rules_count || p.has_output_program) return false;
    const auto *l=Lease(p);
    if(!l || !l->live || !l->bytes || l->size>kBodyMax || !Prepare(l->bytes,l->size,1,candidate.program.view)) return false;
    return CopyProgram(candidate.program.view,candidate.program,1);
}
const PreparedView &CandidateView() { return candidate.program.view; }
bool PreserveProfile(UltimateProfile &p) {
    if(p.schema_version!=kSchema) return true;
    return ValidProfile(p) && BindOwned(p,candidate.program,candidate_lease);
}
bool DecodeProfile(const uint8_t *bytes,size_t size,UltimateProfile &p,PayloadLease &l) {
    p=UltimateProfile_init_default;if(!ScanProfile(bytes,size,l)) return false;
    if(l.live) { p.native_payload.funcs.decode=Decode;p.native_payload.arg=&l; }
    else p.native_payload.funcs.decode=RejectPayload;
    auto stream=pb_istream_from_buffer(bytes,size);
    if(!pb_decode(&stream,UltimateProfile_fields,&p) || stream.bytes_left) {l.Release();return false;}
    if(l.live) Bind(p,l);else p.native_payload={};
    return true;
}
bool PrepareRequest(const uint8_t *bytes,size_t size,ProfileStoreRequest &request,PayloadLease &l) {
    l.Release();Cursor c{bytes,size};bool seen=false;
    while(c.n) {
        uint32_t tag,v;uint8_t wire;const uint8_t *data;size_t n;
        if(!c.Field(tag,wire,data,n,v)) return false;
        if(tag==ProfileStoreRequest_profile_tag) {
            if(seen || wire!=2 || !ScanProfile(data,n,l)) return false;
            seen=true;
        }
    }
    request.profile.native_payload.funcs.decode=l.live?Decode:RejectPayload;
    request.profile.native_payload.arg=l.live?&l:nullptr;return true;
}
bool RejectPayload(pb_istream_t *,const pb_field_t *,void **) { return false; }
void RejectEmbedded(Config &c) { for(auto &p:c.ultimate_profiles) {p.native_payload.funcs.decode=RejectPayload;p.native_payload.arg=nullptr;} }
void ClearEmbeddedCallbacks(Config &c) { for(auto &p:c.ultimate_profiles) p.native_payload={}; }
} // namespace ultimate_native
