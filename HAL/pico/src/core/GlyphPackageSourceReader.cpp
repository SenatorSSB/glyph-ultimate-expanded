#include "core/ProfileSelection.hpp"
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
#include "core/GlyphPackageSourceReader.hpp"
#include "core/CheckedStorage.hpp"
#include "core/ConfigWireValidator.hpp"
#include "core/PackageStorageFence.hpp"
#include "core/Persistence.hpp"
#include "core/ProfileStore.hpp"
#include "core/ProfileStoreName.hpp"
#include "core/Sha256.hpp"
#include "core/config_validation.hpp"
#include <pb_encode.h>
#include <cstring>
#include <climits>

namespace {
using package_storage::Get32;
using package_storage::RecordValid;
struct EnumerationSelection {
    size_t first, capacity, seen;
    package_storage::NamespaceObject *objects;
    size_t count;
};
bool SelectObject(void *context,const CheckedStorage::Entry &entry) {
    auto &selection=*static_cast<EnumerationSelection *>(context);
    if(selection.seen>=selection.first && selection.count<selection.capacity){
        size_t n=0;while(n<sizeof(entry.name)&&entry.name[n])++n;
        if(!n||n>31||n==sizeof(entry.name))return false;
        auto &object=selection.objects[selection.count++];
        object.path[0]='/';
        std::memcpy(object.path+1,entry.name,n);
        object.path[n+1]=0;
        object.bytes=entry.bytes;
        object.directory=entry.directory;
    }
    if(selection.seen==SIZE_MAX)return false;
    ++selection.seen;
    return true; // Enumerate ALL names; callback performs no file operations.
}
bool SelectConfig(const char *path,Persistence::PackageConfigFile &file) {
    if(!path)return false;
    const char *name=path[0]=='/'?path+1:path;
    if(!std::strcmp(name,"config-v2.bin"))file=Persistence::PackageConfigFile::Current;
    else if(!std::strcmp(name,"config-v2.prev"))file=Persistence::PackageConfigFile::Prior;
    else if(!std::strcmp(name,"config-v2.tmp"))file=Persistence::PackageConfigFile::Staged;
    else if(!std::strcmp(name,"config.bin"))file=Persistence::PackageConfigFile::Legacy;
    else if(!std::strcmp(name,"ultimate-migration.src"))file=Persistence::PackageConfigFile::MigrationSource;
    else if(!std::strcmp(name,"ultimate-migration.tmp"))file=Persistence::PackageConfigFile::MigrationTemporary;
    else return false;
    return true;
}
__attribute__((noinline)) bool HashMessage(const pb_msgdesc_t *fields,const void *message,uint8_t out[32]) {
    Sha256 hash;
    pb_ostream_t stream{};
    stream.callback=[](pb_ostream_t *s,const pb_byte_t *bytes,size_t n){
        static_cast<Sha256 *>(s->state)->Update(bytes,n);return true;
    };
    stream.state=&hash;stream.max_size=SIZE_MAX;
    if(!pb_encode(&stream,fields,message))return false;
    hash.Final(out);return true;
}

// Field extraction is complete before the full candidate is encoded.
__attribute__((noinline)) bool ExtractConfigFacts(const ::Config &config,package_storage::ConfigFacts &facts){
    facts.rows=config.game_mode_configs_count;facts.rgbs=config.rgb_configs_count;
    facts.store_format=config.ultimate_profile_store_format;facts.incarnation=config.ultimate_profile_store_incarnation;
    facts.root_format=config.ultimate_profile_root_format;facts.managed_format=config.managed_format;facts.sequence=config.managed_sequence;
    facts.embedded_profiles=config.ultimate_profiles_count;facts.reference_token=config.profile_reference_token;
    facts.reference_id=config.profile_reference_result_id;facts.reference_generation=config.profile_reference_result_store_generation;facts.reference_row=config.profile_reference_result_mode_index;
    static_assert(sizeof(config.profile_reference_digest)==32&&sizeof(config.ultimate_profile_migration_receipt)==32,"source fixed32 digest fields");
    std::memcpy(facts.reference_digest,config.profile_reference_digest,32);std::memcpy(facts.migration_receipt,config.ultimate_profile_migration_receipt,32);
    facts.reference_digest_valid=true;
    if(config.game_mode_configs_count>sizeof(config.game_mode_configs)/sizeof(config.game_mode_configs[0]))return false;
    for(size_t i=0;i<config.game_mode_configs_count;++i){facts.any_row_marker|=config.game_mode_configs[i].managed_format!=0;facts.newer_row_marker|=config.game_mode_configs[i].managed_format>1;}
    return true;
}
struct ConfigEncodingFacts {Sha256 hash;config_wire::Workspace wire;uint32_t crc=~0u;};
// SHA compression scratch is released before wire validation's scalar walk.
__attribute__((noinline)) void UpdateConfigEncodingHash(Sha256 &hash,const pb_byte_t *bytes,size_t n){hash.Update(bytes,n);}

__attribute__((noinline)) bool EncodeConfigFacts(const ::Config &config,package_storage::ConfigFacts &facts){
    size_t bytes=0;if(!pb_get_encoded_size(&bytes,Config_fields,&config)||!bytes||bytes>package_storage::kConfigBodyMaxBytes)return false;
    ConfigEncodingFacts encoding;pb_ostream_t stream{};
    if(!config_wire::Begin(encoding.wire,bytes))return false;
    stream.state=&encoding;stream.max_size=package_storage::kConfigBodyMaxBytes;
    stream.callback=[](pb_ostream_t *out,const pb_byte_t *bytes,size_t n){
        auto &state=*static_cast<ConfigEncodingFacts *>(out->state);
        if(!config_wire::Consume(state.wire,bytes,n))return false;
        UpdateConfigEncodingHash(state.hash,bytes,n);
        while(n--){state.crc^=*bytes++;for(unsigned j=0;j<8;++j)state.crc=(state.crc>>1)^(0xedb88320u&(0u-(state.crc&1)));}
        return true;
    };
    if(!pb_encode(&stream,Config_fields,&config)||stream.bytes_written!=bytes||!config_wire::Finish(encoding.wire))return false;
    encoding.hash.Final(facts.sha);facts.crc=~encoding.crc;facts.body_bytes=stream.bytes_written;return true;
}

uint32_t AppendCrc(uint32_t crc,uint8_t byte){crc^=byte;for(unsigned i=0;i<8;++i)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));return crc;}
struct AppendCursor {
    CheckedStorage::File file;
    bool &failed;
    const char *path=nullptr;
    uint32_t left=0,crc=~0u,expected_crc=0,body_bytes=0;
    uint8_t cache[16]{};
    uint8_t position=0,available=0;
    explicit AppendCursor(bool &f):failed(f){}
    ~AppendCursor(){Close();}
    bool Close(){
        if(!file.opened)return !failed;
        const auto result=CheckedStorage::Close(file);
        if(!result)failed=true;
        return bool(result);
    }
    bool Open(const char *name,uint32_t bytes,uint32_t expected){
        path=name;body_bytes=bytes;expected_crc=expected;size_t size=0;
        auto operation=CheckedStorage::Stat(path,&size,CheckedStorage::Kind::Config);
        if(!operation){failed=true;return false;}
        if(size!=size_t(bytes)+8)return false;
        operation=CheckedStorage::Open(file,path,false,CheckedStorage::Kind::Config);
        if(!operation){failed=true;return false;}
        uint8_t header[8];operation=CheckedStorage::Read(file,header,8);
        if(!operation||operation.bytes!=8){failed=true;return false;}
        if(Get32(header)!=bytes||Get32(header+4)!=expected)return false;
        left=bytes;return true;
    }
    bool Byte(uint8_t &byte){
        if(!left)return false;
        if(position==available){
            const size_t count=left<sizeof(cache)?left:sizeof(cache);
            const auto read=CheckedStorage::Read(file,cache,count);
            if(!read||read.bytes!=count){failed=true;return false;}
            position=0;available=count;
        }
        byte=cache[position++];--left;crc=AppendCrc(crc,byte);return true;
    }
    bool Finish(){
        if(left||position!=available||~crc!=expected_crc)return false;
        size_t size=0;const auto stat=CheckedStorage::Stat(path,&size,CheckedStorage::Kind::Config);
        if(!stat){failed=true;return false;}
        return size==size_t(body_bytes)+8;
    }
};
struct AppendField {
    uint32_t tag=0,length=0;
    uint64_t scalar=0;
    uint8_t key[5]{},size_bytes[5]{},value[10]{};
    uint8_t key_count=0,size_count=0,value_count=0,wire=0;
};
bool AppendVarint(AppendCursor &cursor,uint8_t *raw,uint8_t &count,unsigned maximum,uint64_t &value){
    value=0;count=0;
    for(unsigned i=0;i<maximum;++i){uint8_t byte;if(!cursor.Byte(byte))return false;raw[count++]=byte;
        if(i==9&&byte>1)return false;
        if(maximum==5&&i==4&&byte>15)return false;
        value|=uint64_t(byte&127)<<(7*i);
        if(!(byte&128))return count==1||byte!=0;
    }return false;
}
// Field-parser temporaries end before NextAppendField performs its final stat.
__attribute__((noinline)) bool ReadAppendField(AppendCursor &cursor,AppendField &field){
    uint64_t value=0;field={};
    if(!AppendVarint(cursor,field.key,field.key_count,5,value)||!(field.tag=uint32_t(value)>>3))return false;
    field.wire=value&7;
    if(field.wire==0)return AppendVarint(cursor,field.value,field.value_count,10,field.scalar);
    if(field.wire==2){
        if(!AppendVarint(cursor,field.size_bytes,field.size_count,5,value)||value>cursor.left)return false;
        field.length=value;return true;
    }
    if(field.wire==1)field.length=8;
    else if(field.wire==5)field.length=4;
    else return false;
    return field.length<=cursor.left;
}
bool SkipAppendField(AppendCursor &cursor,const AppendField &field){
    for(uint32_t i=0;i<field.length;++i){uint8_t ignored;if(!cursor.Byte(ignored))return false;}return true;
}
struct AppendShape {
    uint8_t rows,rgbs,root,managed;
    uint32_t sequence;
};
struct AppendProgress {uint32_t rows=0,rgbs=0;uint8_t markers=0;};
bool NextAppendField(AppendCursor &cursor,AppendField &field,const AppendShape &shape,
                     uint32_t kept_rows,uint32_t kept_rgbs,AppendProgress &progress,bool &eof){
    eof=false;
    while(cursor.left){
        if(!ReadAppendField(cursor,field))return false;
        if(field.tag==210||field.tag==211||field.tag==212){
            const unsigned shift=field.tag-210;const auto expected=shift==0?shape.root:shift==1?shape.managed:shape.sequence;
            if(field.wire!=0||field.scalar!=expected||(progress.markers&(1u<<shift)))return false;
            progress.markers|=1u<<shift;continue;
        }
        if(field.tag==1){
            if(field.wire!=2||++progress.rows>shape.rows)return false;
            if(progress.rows>kept_rows){if(!SkipAppendField(cursor,field))return false;continue;}
        }
        if(field.tag==5){
            if(field.wire!=2||++progress.rgbs>shape.rgbs)return false;
            if(progress.rgbs>kept_rgbs){if(!SkipAppendField(cursor,field))return false;continue;}
        }
        return true;
    }
    if(progress.rows!=shape.rows||progress.rgbs!=shape.rgbs||
       (shape.root&&!(progress.markers&1))||(shape.managed&&!(progress.markers&2))||
       (shape.sequence&&!(progress.markers&4)))return false;
    eof=true;return cursor.Finish();
}
__attribute__((noinline)) bool CompareAppendFiles(bool &failed,const char *baseline,const char *current,
    const AppendShape &old,const AppendShape &next,uint32_t old_bytes,uint32_t old_crc,uint32_t next_bytes,uint32_t next_crc){
    AppendCursor a(failed),b(failed);
    if(!a.Open(baseline,old_bytes,old_crc)||!b.Open(current,next_bytes,next_crc))return false;
    AppendProgress ap{},bp{};AppendField af{},bf{};
    for(;;){bool aeof=false,beof=false;
        if(!NextAppendField(a,af,old,old.rows,old.rgbs,ap,aeof)||!NextAppendField(b,bf,next,old.rows,old.rgbs,bp,beof))return false;
        if(aeof||beof){
            if(aeof!=beof)return false;
            const bool ac=a.Close(),bc=b.Close();return ac&&bc&&!failed;
        }
        if(af.key_count!=bf.key_count||std::memcmp(af.key,bf.key,af.key_count)||
           af.size_count!=bf.size_count||std::memcmp(af.size_bytes,bf.size_bytes,af.size_count)||
           af.value_count!=bf.value_count||std::memcmp(af.value,bf.value,af.value_count)||af.length!=bf.length)return false;
        for(uint32_t i=0;i<af.length;++i){uint8_t x,y;if(!a.Byte(x)||!b.Byte(y)||x!=y)return false;}
    }
}
struct ProfileComparison {const uint8_t *bytes;size_t length,offset;};
bool CompareProfile(pb_ostream_t *stream,const pb_byte_t *bytes,size_t n) {
    auto &comparison=*static_cast<ProfileComparison *>(stream->state);
    if(comparison.offset>comparison.length||n>comparison.length-comparison.offset||
       std::memcmp(bytes,comparison.bytes+comparison.offset,n))return false;
    comparison.offset+=n;return true;
}
}
GlyphPackageSourceReader::GlyphPackageSourceReader(ProfileStore &store,Persistence &persistence,bool allow_projection_scratch)
 :_store(store),_persistence(persistence){(void)allow_projection_scratch;}
GlyphPackageSourceReader::~GlyphPackageSourceReader(){ClearProfileLease();}
bool GlyphPackageSourceReader::MountedAndConfigured()const{return _persistence.IsAvailable()&&PackageStorageFence::Available();}
bool GlyphPackageSourceReader::ObservationFailed()const{return _failed;}
void GlyphPackageSourceReader::BeginClassification(){
    _classifying=true; _page_valid=false; _materialized=false; _whole_set=false;
}
void GlyphPackageSourceReader::EndClassification(){
    _classifying=false; _page_valid=false; _materialized=false; _whole_set=false;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::ObjectAt(size_t index,package_storage::NamespaceObject &out,bool &eof){
    out={};eof=false;
    if(!_classifying){
        EnumerationSelection one{index,1,0,&out,0};
        if(!CheckedStorage::Enumerate("/",SelectObject,&one)){_failed=true;return false;}
        eof=!one.count;return true;
    }
    if(_page_valid && index>=_total){eof=true;return true;}
    if(!_page_valid || index<_first || index-_first>=_count){
        const size_t start=index-index%kDirectoryPage;
        EnumerationSelection page{start,kDirectoryPage,0,_objects,0};
        if(!CheckedStorage::Enumerate("/",SelectObject,&page) ||
           (_page_valid && _total!=page.seen)){_failed=true;return false;}
        _first=start;_count=page.count;_total=page.seen;_page_valid=true;
    }
    if(index>=_total){eof=true;return true;}
    out=_objects[index-_first];return true;
}
__attribute__((noinline)) package_storage::Probe GlyphPackageSourceReader::Extent(const char *path,size_t &bytes){
    bytes=0;const auto result=CheckedStorage::Stat(path,&bytes);
    if(result.outcome==CheckedStorage::Outcome::NotFound)return package_storage::Probe::Absent;
    if(!result){_failed=true;return package_storage::Probe::Error;}
    return package_storage::Probe::Present;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Read(const char *path,size_t offset,uint8_t *out,size_t bytes){
    if(offset>INT32_MAX||bytes>SIZE_MAX-offset||(!out&&bytes))return false;
    CheckedStorage::File file;
    auto result=CheckedStorage::Open(file,path,false,CheckedStorage::Kind::Root);
    bool ok=bool(result);
    if(ok&&offset)ok=bool(CheckedStorage::Seek(file,offset));
    if(ok){result=CheckedStorage::Read(file,out,bytes);ok=bool(result)&&result.bytes==bytes;}
    // Failed/lost-open acknowledgement may still own a native handle under a
    // different test adapter; exactly one checked close is mandatory if owned.
    if(file.opened){const auto closed=CheckedStorage::Close(file);if(!closed)ok=false;}
    if(!ok)_failed=true;
    return ok;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::LoadNamedConfig(
    const char *path,uint32_t maximum,uint8_t *sha,uint32_t *crc,uint32_t *bytes,bool *source_valid){
    _materialized=false;
    if(!SelectConfig(path,_config_file))return false;
    _config_facts={}; _config_valid=false;
    _config_outputs={sha,crc,bytes,source_valid,maximum};
    const auto result=_persistence.ObservePackageConfig(_config_file,_persistence.PackageConfigScratch(),
        _config_facts,_config_valid,_config_outputs.maximum);
    if(result==Persistence::LoadResult::StorageFailure)_failed=true;
    if(result!=Persistence::LoadResult::Loaded||_config_facts.bytes>_config_outputs.maximum)return false;
    _materialized=_classifying;
    if(_config_outputs.sha)std::memcpy(_config_outputs.sha,_config_facts.sha,32);
    if(_config_outputs.crc)*_config_outputs.crc=_config_facts.crc;
    if(_config_outputs.bytes)*_config_outputs.bytes=_config_facts.bytes;
    if(_config_outputs.source_valid)*_config_outputs.source_valid=_config_valid;
    return true;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Config(const char *path,uint32_t maximum,package_storage::ConfigFacts &facts){
    std::memset(static_cast<void *>(&facts),0,sizeof(facts));
    // LoadConfigs can revisit the exact file just validated by Scan. Its
    // smaller limit still applies. Never reuse data across classifications,
    // a path change or a failed observation.
    Persistence::PackageConfigFile file;
    if(_classifying && !_failed && _materialized && maximum==package_storage::kConfigBodyMaxBytes &&
       SelectConfig(path,file) && file==_config_file) {
        if(_config_facts.bytes>maximum)return false;
        std::memcpy(facts.sha,_config_facts.sha,sizeof(facts.sha));
        facts.crc=_config_facts.crc;
        facts.body_bytes=_config_facts.bytes;
        facts.source_valid=_config_valid;
    } else if(!LoadNamedConfig(path,maximum,facts.sha,&facts.crc,&facts.body_bytes,&facts.source_valid))return false;
    // Source-invalid canonical objects still expose positive future markers.
    return ExtractConfigFacts(_persistence.PackageConfigScratch(),facts);
}
__attribute__((noinline)) bool GlyphPackageSourceReader::HistoricalRetainedConfig(){
    _materialized=false; _config_valid=false;
    const auto result=_persistence.ObserveHistoricalRetainedConfig(_config_facts,_config_valid);
    if(result==Persistence::LoadResult::StorageFailure)_failed=true;
    return result==Persistence::LoadResult::Loaded&&_config_valid&&!_failed;
}
bool GlyphPackageSourceReader::MaterializeProjection(const char *path){
    Persistence::PackageConfigFile file;
    if(_materialized && SelectConfig(path,file) && file==_config_file)
        return _config_facts.bytes<=package_storage::kConfigBodyMaxBytes;
    return LoadNamedConfig(path,package_storage::kConfigBodyMaxBytes);
}
// Apply the same row, route and lighting ownership rules used at selection.
// Check even rows not eligible for the currently connected receiver.
static __attribute__((noinline)) bool ValidateWholeRows(::Config &config, const uint8_t *prefix) {
    const auto count = package_storage::Get16(prefix+6);
    if (config.game_mode_configs_count != count || config.custom_modes_count ||
        config.keyboard_modes_count || config.profile_reference_token) return false;
    unsigned palettes = 0;
    for (unsigned i=0; i<count; ++i) {
        const auto *e = prefix+320+56*i;
        ProfileStore::Entry entry{};
        entry.id=Get32(e); entry.revision=Get32(e+4); entry.payload_version=Get32(e+12);
        std::memcpy(entry.name,e+20,sizeof(entry.name));
        entry.managed_format=e[53]; entry.owned_row1=e[54]; entry.owned_rgb1=e[55];
        const auto &row = config.game_mode_configs[i];
        if (!row.applicable_backends_count ||
            !profile_selection::BoundPair(config,entry,i,row.applicable_backends[0]) ||
            (row.rgb_config && row.rgb_config != ++palettes)) return false;
    }
    if (palettes != config.rgb_configs_count) return false;
    for (auto id : {COMMS_BACKEND_DINPUT, COMMS_BACKEND_XINPUT,
                    COMMS_BACKEND_GAMECUBE, COMMS_BACKEND_NINTENDO_SWITCH}) {
        if (!profile_selection::UniqueSavedBackend(config,id)) return false;
    }
    for (unsigned i=0; i<config.communication_backend_configs_count; ++i) {
        const auto &route = config.communication_backend_configs[i];
        const auto dest = route.default_mode_config;
        if (dest && (dest>count || !profile_selection::SupportedRoute(route.backend_id) ||
            !profile_selection::Eligible(config.game_mode_configs[dest-1],route.backend_id))) return false;
    }
    return true;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::WholeSetConfig(
        const char *path, const uint8_t *prefix) {
    _whole_set=true;
    return MaterializeProjection(path) && _config_valid &&
        ValidateWholeRows(_persistence.PackageConfigScratch(),prefix);
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Row(const char *path,size_t index,package_storage::RowFacts &facts){
    std::memset(static_cast<void *>(&facts),0,sizeof(facts));
    if(!MaterializeProjection(path))return false;
    const auto &config=_persistence.PackageConfigScratch();
    if(index>=config.game_mode_configs_count||index>=sizeof(config.game_mode_configs)/sizeof(config.game_mode_configs[0]))return false;
    const auto &row=config.game_mode_configs[index];
    facts.mode=row.mode_id;facts.id=row.ultimate_profile_id;facts.engine=row.ultimate_profile_engine;facts.marker=row.managed_format;facts.rgb=row.rgb_config;facts.legacy=row.ultimate_profile_config;facts.custom=row.custom_mode_config;facts.keyboard=row.keyboard_mode_config;
    return HashMessage(GameModeConfig_fields,&row,facts.sha);
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Rgb(const char *path,size_t index,uint8_t sha[32]){
    if(!MaterializeProjection(path))return false;
    const auto &config=_persistence.PackageConfigScratch();
    if(index>=config.rgb_configs_count||index>=sizeof(config.rgb_configs)/sizeof(config.rgb_configs[0]))return false;
    return HashMessage(RgbConfig_fields,&config.rgb_configs[index],sha);
}
__attribute__((noinline)) void GlyphPackageSourceReader::ClearProfileLease(){
    _store._candidate_profile.native_payload={};_profile_lease.Release();
}
__attribute__((noinline)) bool GlyphPackageSourceReader::CanonicalCandidateProfile(const uint8_t *bytes,size_t size){
    ProfileComparison comparison{bytes,size,0};pb_ostream_t stream{};
    stream.callback=CompareProfile;stream.state=&comparison;stream.max_size=size;
    return pb_encode(&stream,UltimateProfile_fields,&_store._candidate_profile)&&comparison.offset==size;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Profile(const uint8_t *body,size_t bytes,bool managed){
    ClearProfileLease();
    const bool valid=ultimate_native::DecodeProfile(body,bytes,_store._candidate_profile,_profile_lease)&&
        _store.ValidateProfile(_store._candidate_profile,managed)&&CanonicalCandidateProfile(body,bytes);
    ClearProfileLease();return valid;
}
__attribute__((noinline)) bool GlyphPackageSourceReader::Native(const char *path,size_t index,const uint8_t *record,size_t bytes){
    ClearProfileLease();
    if(!RecordValid(record,bytes))return false;
    _native_record=record; _native_bytes=bytes; _native_index=index;
    if(!MaterializeProjection(path)||!_config_valid)return false;
    return ValidateMaterializedNative();
}
__attribute__((noinline)) bool GlyphPackageSourceReader::ValidateMaterializedNative(){
    const auto *record=_native_record;
    const auto bytes=_native_bytes, index=_native_index;
    const auto &config=_persistence.PackageConfigScratch();
    if(index>=config.game_mode_configs_count||index>=sizeof(config.game_mode_configs)/sizeof(config.game_mode_configs[0]))return false;
    const auto &row=config.game_mode_configs[index];
    if(!ProfileStoreNameValid(row.name,sizeof(row.name))||row.mode_id!=MODE_ULTIMATE||row.ultimate_profile_id!=Get32(record+12)||row.ultimate_profile_engine!=1||row.managed_format!=1||row.ultimate_profile_config||row.custom_mode_config||row.keyboard_mode_config)return false;
    const bool valid=ultimate_native::DecodeProfile(record+128,Get32(record+20),_store._candidate_profile,_profile_lease)&&
        _store._candidate_profile.schema_version==ultimate_native::kSchema&&_store.ValidateProfile(_store._candidate_profile,true)&&
        (!_whole_set||ultimate_native::CandidateView().engine_abi==ultimate_native::kBundleAbi)&&
        ultimate_native::ContextMatches(ultimate_native::CandidateView(),row)&&CanonicalCandidateProfile(record+128,Get32(record+20));
    ClearProfileLease();return valid;
}

#endif

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
namespace {
// Error formatting storage lives only in the validation phase, after encoding.
__attribute__((noinline)) bool ValidateDescribedConfig(Persistence &source,const ::Config &config){
    ConfigValidationError error;return source.ValidateConfig(config,error);
}
}
__attribute__((noinline)) bool GlyphPackageSourceReader::DescribeConfig(const ::Config &config,package_storage::ConfigFacts &facts){
    std::memset(static_cast<void *>(&facts),0,sizeof(facts));
    if(!ExtractConfigFacts(config,facts)||!EncodeConfigFacts(config,facts))return false;
    facts.source_valid=ValidateDescribedConfig(_persistence,config);return true;
}
#endif

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
__attribute__((noinline)) bool GlyphPackageSourceReader::AppendConfig(const char *baseline,const char *current){
    uint32_t old_crc=0,old_bytes=0,next_crc=0,next_bytes=0;bool valid=false;
    if(!LoadNamedConfig(baseline,package_storage::kConfigBodyMaxBytes,nullptr,&old_crc,&old_bytes,&valid)||!valid)return false;
    const auto &first=_persistence.PackageConfigScratch();
    if(first.game_mode_configs_count>=30||first.rgb_configs_count>30||first.managed_sequence==UINT32_MAX||first.ultimate_profile_root_format!=(first.managed_sequence?3u:2u)||first.managed_format!=(first.managed_sequence?1u:0u))return false;
    const AppendShape old{uint8_t(first.game_mode_configs_count),uint8_t(first.rgb_configs_count),uint8_t(first.ultimate_profile_root_format),uint8_t(first.managed_format),first.managed_sequence};
    if(!LoadNamedConfig(current,package_storage::kConfigBodyMaxBytes,nullptr,&next_crc,&next_bytes,&valid)||!valid)return false;
    const auto &second=_persistence.PackageConfigScratch();
    if(second.game_mode_configs_count!=unsigned(old.rows)+1||second.rgb_configs_count>30||(second.rgb_configs_count!=old.rgbs&&second.rgb_configs_count!=unsigned(old.rgbs)+1)||second.ultimate_profile_root_format!=3||second.managed_format!=1||second.managed_sequence!=old.sequence+1)return false;
    const AppendShape next{uint8_t(second.game_mode_configs_count),uint8_t(second.rgb_configs_count),3,1,second.managed_sequence};
    return CompareAppendFiles(_failed,baseline,current,old,next,old_bytes,old_crc,next_bytes,next_crc);
}
#endif

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
namespace {
// Project each side of the operation to the very same canonical Config. The
// actual publisher and decoder are independent of this read-only verification.
// All edits live in the reader's scratch and the next LoadNamedConfig replaces
// them. Do not touch ConfigWriteCandidate, which may hold a pending save.
bool ProjectLifecycleConfig(::Config &c, const package_storage::IntentFacts &i, bool before) {
    const bool erase = i.operation == 20;
    if (c.ultimate_profiles_count ||
        c.game_mode_configs_count != (before ? i.baseline_rows : i.final_rows) ||
        c.rgb_configs_count != (before ? i.baseline_rgbs : i.final_rgbs) ||
        c.managed_sequence != (before ? i.baseline_sequence : i.sequence) ||
        c.managed_format != 1 || c.ultimate_profile_root_format != 3) return false;
    if (package_storage::ManagementOperation(i.operation)) {
        if (i.operation == 21) {
            const auto connection=static_cast<CommunicationBackendId>(i.connection_backend);
            size_t row=0;
            auto *backend=profile_selection::UniqueSavedBackend(c,connection);
            if(!backend || !profile_selection::SavedDefaultRow(c,i.id,i.default_binding,connection,row) ||
               row!=i.row || (!before && backend->default_mode_config!=row+1))return false;
            backend->default_mode_config = 0;
        }
        c.managed_sequence = i.baseline_sequence;
        return true;
    }
    if (before && erase) {
        if (c.profile_reference_token && (c.profile_reference_result_mode_index >= i.row ||
                                          c.profile_reference_result_id == i.id)) return false;
        for (size_t j = 0; j < c.communication_backend_configs_count; ++j) {
            auto &dest = c.communication_backend_configs[j].default_mode_config;
            if (dest == i.row + 1) return false;
            if (dest > i.row + 1) --dest;
        }
    }
    if (before || !erase) {
        if (i.row >= c.game_mode_configs_count) return false;
        auto &target = c.game_mode_configs[i.row];
        const uint32_t rgb = before ? i.old_rgb : i.rgb;
        if (target.managed_format != 1 || target.ultimate_profile_id != i.id ||
            target.rgb_config != rgb || target.mode_id != MODE_ULTIMATE) return false;
        if (i.operation == 17 || erase) {
            // Remove the owned row and RGB on both sides, accounting for
            // dense references on every other row. No other field is elided.
            if (rgb) {
                if (rgb > c.rgb_configs_count) return false;
                for (size_t k = 0; k < c.game_mode_configs_count; ++k) {
                    if (k == i.row) continue;
                    auto &other = c.game_mode_configs[k].rgb_config;
                    if (other == rgb) return false;
                    if (other > rgb) --other;
                }
                for (size_t k = rgb; k < c.rgb_configs_count; ++k)
                    c.rgb_configs[k - 1] = c.rgb_configs[k];
                --c.rgb_configs_count;
            }
            for (size_t k = i.row + 1; k < c.game_mode_configs_count; ++k)
                c.game_mode_configs[k - 1] = c.game_mode_configs[k];
            --c.game_mode_configs_count;
        } else if (i.operation == 18) {
            target.name[0] = 0;
        }
    }
    c.managed_sequence = i.baseline_sequence;
    return true;
}
}

__attribute__((noinline)) bool GlyphPackageSourceReader::LifecycleConfig(const char *prior,
        const char *current, const package_storage::IntentFacts &intent) {
    uint8_t before[32], after[32];
    auto &c = _persistence.PackageConfigScratch();
    const bool matches=LoadNamedConfig(prior,package_storage::kConfigBodyMaxBytes) && _config_valid && ProjectLifecycleConfig(c,intent,true) &&
        HashMessage(Config_fields,&c,before) && LoadNamedConfig(current,package_storage::kConfigBodyMaxBytes) && _config_valid &&
        ProjectLifecycleConfig(c,intent,false) && HashMessage(Config_fields,&c,after) &&
        !std::memcmp(before,after,32);
    // Projection deliberately edited the materialized scratch. Later Row/Native
    // observations must obtain the exact file again even in this same lease.
    _materialized=false;
    return matches;
}
#endif
