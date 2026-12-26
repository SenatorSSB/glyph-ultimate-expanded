// Host-only harness: every production body is included/linked from --repo.
// Formatting/seeding is confined to mode `seed`. Modes execute/inspect consume
// exactly 512 KiB raw NOR images; neither formats nor recreates namespace files.
#include "ProfileStore.cpp"
#include "core/ProfileSelection.hpp"
#include "core/RecoveryInitialization.hpp"
#include "glyph_config_validation.hpp"
#include "comms/ConfiguratorBackend.hpp"
#include <lfs.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace test {
using Bytes=std::vector<uint8_t>;
using Files=std::map<std::string,Bytes>;
constexpr size_t kNorBytes=524288;
lfs_t fs{};lfs_config cfg{};Bytes nor(kNorBytes,0xff),cut;
bool mounted=false, fault_hit=false, trace_enabled=false;
size_t programs=0,erases=0,syncs=0,reads=0,target=SIZE_MAX,reentries=0,hidden_checks=0;
std::string output_dir;
struct Event { size_t index;unsigned kind,operation,when,call_phase,intent_phase;std::string path; };
std::vector<Event> events;
void need(bool value,const std::string &why){if(!value)throw std::runtime_error(why);}
std::string path(const std::string &name){return output_dir+"/"+name;}
Bytes input(const std::string &filename){std::ifstream in(filename,std::ios::binary);need(bool(in),"open input "+filename);return Bytes(std::istreambuf_iterator<char>(in),{});}
void output(const std::string &filename,const Bytes &bytes){std::ofstream out(filename,std::ios::binary);need(bool(out),"open output "+filename);out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());need(bool(out),"write output "+filename);}
void append_word(Bytes &out,uint32_t value){for(unsigned i=0;i<4;++i)out.push_back(uint8_t(value>>(8*i)));}
uint32_t word(const Bytes &bytes,size_t &at){need(at<=bytes.size()&&bytes.size()-at>=4,"word extent");const auto value=package_storage::Get32(bytes.data()+at);at+=4;return value;}
std::vector<Bytes> requests(const std::string &filename){auto bytes=input(filename);size_t at=0;const auto count=word(bytes,at);std::vector<Bytes> result;
 for(size_t i=0;i<count;++i){const auto n=word(bytes,at);need(n<=bytes.size()-at,"request extent");result.emplace_back(bytes.begin()+at,bytes.begin()+at+n);at+=n;}need(at==bytes.size(),"request trailing bytes");return result;}
Files namespace_input(const std::string &filename){auto bytes=input(filename);size_t at=0;Files files;auto n=word(bytes,at);
 for(size_t i=0;i<n;++i){auto length=word(bytes,at);need(length<=bytes.size()-at,"name extent");std::string name(reinterpret_cast<const char*>(bytes.data()+at),length);at+=length;length=word(bytes,at);need(length<=bytes.size()-at,"file extent");files.emplace(name,Bytes(bytes.begin()+at,bytes.begin()+at+length));at+=length;}need(at==bytes.size(),"namespace trailing bytes");return files;}
int read(const lfs_config*,lfs_block_t block,lfs_off_t offset,void *out,lfs_size_t bytes){++reads;if(block>=128||offset>4096||bytes>4096-offset)return LFS_ERR_INVAL;std::memcpy(out,nor.data()+4096*block+offset,bytes);return 0;}
int program(const lfs_config*,lfs_block_t block,lfs_off_t offset,const void *in,lfs_size_t bytes){++programs;if(block>=128||offset>4096||bytes>4096-offset)return LFS_ERR_INVAL;auto *dest=nor.data()+4096*block+offset;const auto *source=static_cast<const uint8_t*>(in);for(size_t i=0;i<bytes;++i){if((dest[i]&source[i])!=source[i])return LFS_ERR_CORRUPT;dest[i]&=source[i];}return 0;}
int erase(const lfs_config*,lfs_block_t block){++erases;if(block>=128)return LFS_ERR_INVAL;std::fill_n(nor.data()+4096*block,4096,0xff);return 0;}
int sync(const lfs_config*){++syncs;return 0;}
void configure(){cfg.read=read;cfg.prog=program;cfg.erase=erase;cfg.sync=sync;cfg.read_size=cfg.prog_size=cfg.cache_size=256;cfg.block_size=4096;cfg.block_count=128;cfg.lookahead_size=256;cfg.block_cycles=16;}
void mount_image(const std::string &filename){nor=input(filename);need(nor.size()==kNorBytes,"raw NOR extent512KiB");const auto before=nor;const auto p=programs,e=erases;mounted=lfs_mount(&fs,&cfg)==0;need(nor==before&&programs==p&&erases==e,"restart mount must not format/program/erase");}
void no_handles(){need(fs.mlist==nullptr,"no live native file/directory handles");}
Files files(){Files result;if(!mounted)return result;lfs_dir_t directory{};need(lfs_dir_open(&fs,&directory,"/")==0,"dump directory open");lfs_info info{};int rc;
 while((rc=lfs_dir_read(&fs,&directory,&info))>0){if(!std::strcmp(info.name,".")||!std::strcmp(info.name,".."))continue;need(info.type==LFS_TYPE_REG,"unexpected directory");std::string name="/"+std::string(info.name);Bytes bytes(info.size);lfs_file_t file{};need(lfs_file_open(&fs,&file,name.c_str(),LFS_O_RDONLY)==0,"dump file open");const auto read=lfs_file_read(&fs,&file,bytes.data(),bytes.size());const auto closed=lfs_file_close(&fs,&file);need(read==int(bytes.size())&&closed==0,"dump exact read/close");result.emplace(std::move(name),std::move(bytes));}
 const auto closed=lfs_dir_close(&fs,&directory);need(rc==0&&closed==0,"dump directory close");no_handles();return result;}
void dump_files(const std::string &filename){const auto all=files();Bytes bytes;append_word(bytes,all.size());for(const auto &item:all){append_word(bytes,item.first.size());bytes.insert(bytes.end(),item.first.begin(),item.first.end());append_word(bytes,item.second.size());bytes.insert(bytes.end(),item.second.begin(),item.second.end());}output(filename,bytes);}
std::string quoted(const std::string &s){std::string out="\"";for(char c:s){if(c=='"'||c=='\\')out+='\\';out+=c;}return out+'"';}
void trace(){std::ofstream out(path("trace.json"));out<<"[";bool first=true;for(const auto &e:events){if(!first)out<<",";first=false;out<<"{\"index\":"<<e.index<<",\"kind\":"<<e.kind<<",\"operation\":"<<e.operation<<",\"when\":"<<e.when<<",\"call_phase\":"<<e.call_phase<<",\"intent_phase\":"<<e.intent_phase<<",\"path\":"<<quoted(e.path)<<"}";}out<<"]\n";}
// Save the simulated flash at publication boundaries. Reboot each copy in
// its own process so RAM from a successful operation cannot aid recovery.
CheckedStorage::Fault snapshot(CheckedStorage::Kind, CheckedStorage::Operation op,
                               CheckedStorage::Phase phase, const char *name) {
    using namespace CheckedStorage;
    if (phase != Phase::After || !name) return Fault::None;
    if (*name=='/') ++name;
    const std::string file(name);
    if (file=="settings.stage" || file=="whole-set.stage" || file=="config-v2.tmp") {
        if (op==Operation::OpenWrite) output(path(file+"-open.nor"),nor);
        if (op==Operation::Sync) output(path(file+"-sync.nor"),nor);
        if (op==Operation::Rename) output(path(file+"-rename.nor"),nor);
    }
    if (op==Operation::Remove && file=="config-v2.prev") output(path("retire.nor"),nor);
    return Fault::None;
}
CheckedStorage::Fault hook(CheckedStorage::Kind kind,CheckedStorage::Operation operation,CheckedStorage::Phase when,const char *name){
 if(!trace_enabled||!PackageStorageFence::WriteOwner())return CheckedStorage::Fault::None;
 const auto index=events.size();events.push_back({index,unsigned(kind),unsigned(operation),unsigned(when),unsigned(package_call.phase),package_storage::Get32(initialization_owner.intent+12),name?name:""});
 if(index!=target)return CheckedStorage::Fault::None;
 fault_hit=true;cut=nor;output(path("cut.nor"),cut);
 return when==CheckedStorage::Phase::Before?CheckedStorage::Fault::Fail:CheckedStorage::Fault::LostAcknowledgement;
}
void response(const PackageResponse &r,const std::string &name){size_t bytes=0;need(pb_get_encoded_size(&bytes,PackageResponse_fields,&r),"response size");Bytes out(bytes);auto stream=pb_ostream_from_buffer(out.data(),out.size());need(pb_encode(&stream,PackageResponse_fields,&r),"response encode");output(path(name+".pb"),out);}
bool dispatch(const Bytes &bytes,PackageResponse &response,bool wide=false){glyph_package::EnvelopePhase phase{};if(!glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),phase))return false;phase.wide_config=wide;const bool result=profile_store.DispatchPackage(phase,response);
 need(!phase.package.bytes&&!phase.native.bytes&&!phase.metadata.bytes&&!phase.order.bytes&&
      !phase.request.package_body.funcs.decode&&!phase.request.ordered_profiles.funcs.decode,
      "dispatch releases borrowed request callbacks");no_handles();return result;}
Bytes encoded_envelope(const PackageEnvelope &request){size_t n=0;need(pb_get_encoded_size(&n,PackageEnvelope_fields,&request),"request encode size");Bytes out(n);auto stream=pb_ostream_from_buffer(out.data(),out.size());need(pb_encode(&stream,PackageEnvelope_fields,&request),"request encode");return out;}
void hidden_id(uint32_t id){if(!id)return;for(size_t i=0;i<profile_store.Count();++i)need(profile_store.EntryAt(i)->id!=id,"pending absent from LIST");UltimateProfile scratch=UltimateProfile_init_default;need(profile_store.Read(id,scratch)!=ProfileStore::Status::Ok,"pending absent from READ");ProfileStore::Status state;need(!profile_store.Activate(id,&state),"pending cannot activate");++hidden_checks;}
// Geometry contradiction injection at the existing ProfileStoreStorage seam.
// Namespace/config/native reads still bind the real mounted production adapter.
bool recheck_armed=false,recheck_hit=false,recheck_drift=false;
const char *recheck_path=nullptr;
CheckedStorage::Phase recheck_when=CheckedStorage::Phase::Before;
CheckedStorage::Fault recheck_hook(CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase when,const char *name){
 if(!recheck_armed||recheck_hit||op!=CheckedStorage::Operation::Read||when!=recheck_when||!name||!recheck_path)return CheckedStorage::Fault::None;
 const char *actual=name+(name[0]=='/');const char *wanted=recheck_path+(recheck_path[0]=='/');
 if(std::strcmp(actual,wanted))return CheckedStorage::Fault::None;
 need(programs==0&&erases==0,"final preflight probe cannot hit after earlier publication");
 need(!PackageStorageFence::WriteOwner(),"final baseline probe precedes writer admission");recheck_hit=true;
 if(recheck_drift){
  // Actual final root reads target this existing chunk. Change the successfully
  // read destination only: no IO error, persistent mutation or fake new root.
  PackageWorkspace().read_chunk[0]^=1;return CheckedStorage::Fault::None;
 }
 return when==CheckedStorage::Phase::Before?CheckedStorage::Fault::Fail:CheckedStorage::Fault::LostAcknowledgement;
}
class UnderreportedStorage final : public ProfileStoreStorage {
 MountedStorage source;
 public:
 bool final_recheck=false,geometry_called=false;
 bool Write(const char *p,const uint8_t *b,size_t n)override{return source.Write(p,b,n);}
 bool Read(const char *p,uint8_t *b,size_t n)override{return source.Read(p,b,n);}
 size_t Size(const char *p)override{return source.Size(p);}
 bool Exists(const char *p)override{return source.Exists(p);}
 bool Remove(const char *p)override{return source.Remove(p);}
 bool Rename(const char *a,const char *b)override{return source.Rename(a,b);}
 Result CheckedWrite(const char *p,const uint8_t *b,size_t n,CheckedStorage::Kind k)override{return source.CheckedWrite(p,b,n,k);}
 Result CheckedRead(const char *p,uint8_t *b,size_t n,CheckedStorage::Kind k)override{return source.CheckedRead(p,b,n,k);}
 Result Probe(const char *p,size_t *n=nullptr)override{return source.Probe(p,n);}
 Result CheckedRename(const char *a,const char *b,CheckedStorage::Kind k)override{return source.CheckedRename(a,b,k);}
 Result CheckedRemove(const char *p)override{return source.CheckedRemove(p);}
 bool ReadRange(const char *p,size_t o,uint8_t *b,size_t n)override{return source.ReadRange(p,o,b,n);}
 bool Enumerate(CheckedStorage::Visitor v,void *c)override{return source.Enumerate(v,c);}
 bool Geometry(CheckedStorage::Geometry &g)override{geometry_called=true;if(!source.Geometry(g))return false;if(final_recheck){recheck_armed=true;return true;}g.used_bytes=0;g.free_bytes=g.total_bytes;return true;}
};
class FallbackBacking final : public ProfileStoreStorage {
 public:
 Files items;unsigned writes=0,removes=0,renames=0;bool revoke_after_write=false;
 bool Write(const char *p,const uint8_t *b,size_t n)override{++writes;items[p]=Bytes(b,b+n);if(revoke_after_write)PackageStorageFence::Fence();return true;}
 bool Read(const char *p,uint8_t *b,size_t n)override{auto it=items.find(p);if(it==items.end()||it->second.size()!=n)return false;std::memcpy(b,it->second.data(),n);return true;}
 size_t Size(const char *p)override{return items.count(p)?items.at(p).size():0;}
 bool Exists(const char *p)override{return items.count(p);}
 bool Remove(const char *p)override{++removes;items.erase(p);return true;}
 bool Rename(const char *a,const char *b)override{++renames;if(!items.count(a))return false;items[b]=items.at(a);items.erase(a);return true;}
};
bool fallback_authorize(void*,PackageStorageFence::WriteKind,uint64_t token,CheckedStorage::Operation operation,const char *p,const char *dest){
 if(token!=7)return false;
 if(operation==CheckedStorage::Operation::OpenWrite)return p&&!std::strcmp(p,"/t");
 if(operation==CheckedStorage::Operation::Remove)return p&&!std::strcmp(p,"/d");
 if(operation==CheckedStorage::Operation::Rename)return p&&dest&&!std::strcmp(p,"/t")&&!std::strcmp(dest,"/d");
 return false;
}
void owner_aliases(){need(sizeof(package_storage::ClassificationWorkspace)<=sizeof(publication_readback),"classifier existing readback owner");need(sizeof(initialization_owner)<=((3908+alignof(decltype(initialization_owner))-1)/alignof(decltype(initialization_owner)))*alignof(decltype(initialization_owner)),"initialization owner extent");need(reinterpret_cast<void*>(&initialization_owner.v2)==reinterpret_cast<void*>(&initialization_owner.body)&&reinterpret_cast<void*>(&initialization_owner.body)==reinterpret_cast<void*>(&initialization_owner.intent),"real initialization aliases");need(reinterpret_cast<void*>(&publication_owner.legacy)==reinterpret_cast<void*>(&publication_owner.package),"publication owner alias");need(reinterpret_cast<void*>(&prepared_create_owner.legacy)==reinterpret_cast<void*>(&prepared_create_owner.package),"request preparation owner alias");}
void summary(bool unchanged,bool hidden,size_t inspected){std::ofstream out(path("summary.json"));out<<"{\"mounted\":"<<(mounted?"true":"false")<<",\"fault_hit\":"<<(fault_hit?"true":"false")<<",\"trace_events\":"<<events.size()<<",\"programs\":"<<programs<<",\"erases\":"<<erases<<",\"syncs\":"<<syncs<<",\"unchanged\":"<<(unchanged?"true":"false")<<",\"no_handles\":true,\"pending_hidden\":"<<(hidden?"true":"false")<<",\"inspected\":"<<inspected<<",\"reentries\":"<<reentries<<",\"hidden_checks\":"<<hidden_checks<<"}\n";}
void shutdown(){if(mounted){const auto before=nor;need(lfs_unmount(&fs)==0,"unmount");need(nor==before,"unmount must preserve NOR");mounted=false;}}
}
lfs_t *CheckedStorageTestMount(){return test::mounted?&test::fs:nullptr;}

#if defined(GLYPH_BOOT_PROBE)
#include "boot_probe.hpp"
#endif
#if defined(GLYPH_FACTORY_PROBE)
#include "factory.hpp"
#include "startup.hpp"
#endif
int main(int argc,char **argv){using namespace test;try{
 need(argc>=2,"mode required");configure();owner_aliases();
#if defined(GLYPH_FACTORY_PROBE)
 if(!std::strcmp(argv[1],"startup"))return startup_test::run();
 if(!std::strcmp(argv[1],"factory-generate") && argc==3)return factory_test::generate(argv[2]);
 if(!std::strcmp(argv[1],"factory-boot") && argc==5)return factory_test::boot(argv[2],argv[3],argv[4]);
#endif
// No Persistence/ProfileStore storage routine is invoked by this mode.
if(!std::strcmp(argv[1],"wire-requests")){
 need(argc==4,"wire-requests PACKED_REQUESTS OUTPUT_JSON");
 const auto all=requests(argv[2]);std::ofstream report(argv[3]);
 need(bool(report),"wire results output open");report<<"[";bool first=true;
 for(size_t i=0;i<all.size();++i){
  const auto &bytes=all[i];glyph_package::EnvelopePhase phase{};
  const auto route=glyph_package::RouteProtocol(bytes.data(),bytes.size());
  const bool canonical=glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),phase);
  bool body_attempted=false,body_valid=false;
  if(canonical&&phase.request.operation==PackageOperation_CREATE_PACKAGE){
   body_attempted=true;
   ::new(&initialization_owner.body)PackageBody;
   body_valid=glyph_package::DecodeCanonicalBody(phase,initialization_owner.body);
   initialization_owner.body.native_body={};initialization_owner.body.authoring_metadata={};initialization_owner.body.~PackageBody();
  }
  phase.Release();
  need(!phase.package.bytes&&!phase.native.bytes&&!phase.metadata.bytes&&!phase.request.package_body.funcs.decode,"wire probe ends borrowed callbacks");
  if(!first)report<<",";first=false;
  report<<"{\"index\":"<<i<<",\"route\":"<<unsigned(route)
   <<",\"canonical_request\":"<<(canonical?"true":"false")
   <<",\"body_attempted\":"<<(body_attempted?"true":"false")
   <<",\"canonical_body\":"<<(body_valid?"true":"false")<<"}";
 }
 report<<"]\n";report.close();need(bool(report),"wire output close");
 need(!mounted&&reads==0&&programs==0&&erases==0&&syncs==0,"pure wire probe performs no storage operation");
 no_handles();return 0;
}

 if(!std::strcmp(argv[1],"observe-historical")||!std::strcmp(argv[1],"observe-historical-faults")||!std::strcmp(argv[1],"observe-configs")||!std::strcmp(argv[1],"observe-configs-faults")||!std::strcmp(argv[1],"observe-configs-facts")){
  const bool historical=!std::strcmp(argv[1],"observe-historical")||!std::strcmp(argv[1],"observe-historical-faults");
  const bool inject=!std::strcmp(argv[1],"observe-configs-faults")||!std::strcmp(argv[1],"observe-historical-faults");
  const auto observe=[&](Persistence::PackageConfigFacts &facts,bool &valid){
   return historical?persistence.ObserveHistoricalRetainedConfig(facts,valid):
    persistence.ObservePackageConfig(Persistence::PackageConfigFile::Current,persistence.PackageConfigScratch(),facts,valid,65536);
  };
  // Synthetic NOR setup only; production observation itself must never write.
  need(lfs_format(&fs,&cfg)==0&&lfs_mount(&fs,&cfg)==0,"observation fixture mount");mounted=true;
  need(persistence.SetValidator(validate_glyph_config),"source Config validator");
  std::string hex;
  while(std::getline(std::cin,hex)){
   need(hex.size()%2==0,"Config hex extent");Bytes body(hex.size()/2);
   for(size_t i=0;i<body.size();++i){const auto pair=hex.substr(2*i,2);body[i]=std::strtoul(pair.c_str(),nullptr,16);}
   Bytes wrapped;append_word(wrapped,body.size());append_word(wrapped,package_storage::Crc32(body.data(),body.size()));wrapped.insert(wrapped.end(),body.begin(),body.end());
   lfs_file_t seed{};need(lfs_file_open(&fs,&seed,historical?"/config.bin":"/config-v2.bin",LFS_O_WRONLY|LFS_O_CREAT|LFS_O_TRUNC)==0,"Config seed open");
   need(lfs_file_write(&fs,&seed,wrapped.data(),wrapped.size())==int(wrapped.size()),"Config seed write");need(lfs_file_close(&fs,&seed)==0,"Config seed close");
   const auto before=nor;const auto p=programs,e=erases;Persistence::PackageConfigFacts facts{};bool source=false;
   const auto result=observe(facts,source);
   no_handles();need(nor==before&&programs==p&&erases==e,"Config observation write-free");
   if(result==Persistence::LoadResult::Loaded){
    need(facts.bytes==body.size()&&facts.crc==package_storage::Crc32(body.data(),body.size()),"exact observed extent/CRC");
    Sha256 hash;hash.Update(body.data(),body.size());uint8_t digest[32];hash.Final(digest);need(!std::memcmp(digest,facts.sha,32),"exact observed SHA");
   }
   if(inject&&result==Persistence::LoadResult::Loaded){
    // Enumerate this actual observation's read/seek seams, then independently
    // fail each one before/after. No fault selection changes production code.
    static size_t seen,fail_at;static bool historical_faults;historical_faults=historical;seen=0;fail_at=SIZE_MAX;
    const auto fault=[](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase,const char*){
     if(!historical_faults&&op!=CheckedStorage::Operation::Read&&op!=CheckedStorage::Operation::Seek)return CheckedStorage::Fault::None;
     const auto index=seen++;return index==fail_at?CheckedStorage::Fault::Fail:CheckedStorage::Fault::None;
    };
    CheckedStorage::SetFaultHook(fault);
    Persistence::PackageConfigFacts observed{};bool valid=false;
    need(observe(observed,valid)==Persistence::LoadResult::Loaded,"fault census positive");
    const auto seams=seen;
    const size_t count=body.size()>8191?32:seams;
    for(size_t selected=0;selected<count;++selected){
     const size_t i=count==seams?selected:selected*(seams-1)/(count-1);
     seen=0;fail_at=i;
     need(observe(observed,valid)==Persistence::LoadResult::StorageFailure,"Config read/seek failure is storage uncertainty");
     need(seen>i,"Config fault reached");no_handles();need(nor==before&&programs==p&&erases==e,"faulted Config observation write-free");
    }
    CheckedStorage::SetFaultHook(nullptr);
    std::cerr<<"observation fault seams "<<count<<" of "<<seams<<" bytes "<<body.size()<<"\n";
    // Positive short reads do not set CheckedStorageFile::_failed. Move only
    // the synthetic read cursor to EOF after an acknowledged read, so the
    // next decoder/comparison read can return zero without a negative error.
    // A later seek can legitimately repair the cursor; canonical valid bytes
    // must then be Loaded, otherwise actual I/O uncertainty is StorageFailure.
    static size_t reads_seen,short_at;reads_seen=0;short_at=SIZE_MAX;
    const auto short_read=[](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase when,const char*){
     if(op!=CheckedStorage::Operation::Read||when!=CheckedStorage::Phase::After)return CheckedStorage::Fault::None;
     if(reads_seen++==short_at){
      for(auto *entry=fs.mlist;entry;entry=entry->next)if(entry->type==LFS_TYPE_REG){
       auto *file=reinterpret_cast<lfs_file_t*>(entry);
       need(lfs_file_seek(&fs,file,0,LFS_SEEK_END)>=0,"synthetic short-read cursor");
      }
     }
     return CheckedStorage::Fault::None;
    };
    CheckedStorage::SetFaultHook(short_read);
    need(observe(observed,valid)==Persistence::LoadResult::Loaded,"short-read census positive");
    const auto read_seams=reads_seen;const size_t short_count=body.size()>8191?32:read_seams;
    for(size_t selected=0;selected<short_count;++selected){
     reads_seen=0;short_at=short_count==read_seams?selected:selected*(read_seams-1)/(short_count-1);
     const auto outcome=observe(observed,valid);
     need(outcome==Persistence::LoadResult::Loaded||outcome==Persistence::LoadResult::StorageFailure,"short read never becomes canonical rejection");
     need(reads_seen>short_at,"short-read seam reached");no_handles();need(nor==before&&programs==p&&erases==e,"short-read observation write-free");
    }
    CheckedStorage::SetFaultHook(nullptr);
    std::cerr<<"short-read fault seams "<<short_count<<" of "<<read_seams<<" bytes "<<body.size()<<"\n";
   }
   if(historical&&result==Persistence::LoadResult::Loaded){
    Persistence::PackageConfigFacts current{};bool valid=false;
    need(persistence.ObservePackageConfig(Persistence::PackageConfigFile::Legacy,persistence.PackageConfigScratch(),current,valid,65536)==Persistence::LoadResult::Rejected,"historical recognition cannot relax current observer");
   }
   if(!std::strcmp(argv[1],"observe-configs-facts")){
    std::cout<<unsigned(result)<<" "<<source;
    if(result==Persistence::LoadResult::Loaded){ConfigValidationError error{};need(persistence.ValidateConfig(persistence.PackageConfigScratch(),error)==source,"source validation consistency");
     std::cout<<" "<<unsigned(error.length)<<" ";const char hexchars[]="0123456789abcdef";
     for(size_t i=0;i<error.length;++i){const auto byte=static_cast<unsigned char>(error.message[i]);std::cout<<hexchars[byte>>4]<<hexchars[byte&15];}
    }
    std::cout<<"\n";
   }else std::cout<<(result==Persistence::LoadResult::Loaded&&(!historical||source)?0:1)<<"\n";
  }
  shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"seed")){
  need(argc==4,"seed NAMESPACE NOR");const auto all=namespace_input(argv[2]);need(lfs_format(&fs,&cfg)==0&&lfs_mount(&fs,&cfg)==0,"explicit test seed format/mount");mounted=true;
  for(const auto &item:all){lfs_file_t file{};need(lfs_file_open(&fs,&file,item.first.c_str(),LFS_O_WRONLY|LFS_O_CREAT|LFS_O_TRUNC)==0,"seed open");need(lfs_file_write(&fs,&file,item.second.data(),item.second.size())==int(item.second.size()),"seed transfer");need(lfs_file_close(&fs,&file)==0,"seed close");}
  need(files()==all,"seed exact namespace");no_handles();output(argv[3],nor);shutdown();return 0;
 }
 need(argc>=5,"execute|inspect NOR REQUESTS OUTDIR");output_dir=argv[4];mount_image(argv[2]);need(persistence.SetValidator(validate_glyph_config),"configured actual source validator");
#if defined(GLYPH_FACTORY_PROBE)
 if(!std::strcmp(argv[1],"managed-boot-check"))
    return factory_test::managed_boot_check(!std::strcmp(argv[3],"fail-tail"));
#endif
 if(!std::strcmp(argv[1],"config-load-outcome")){
  const auto before=nor;const auto p=programs,e=erases;
  Config saved=Config_init_default;const auto result=persistence.LoadConfigChecked(saved);
  need(nor==before&&programs==p&&erases==e,"Config outcome read-only");no_handles();
  std::cout<<unsigned(result)<<"\n";shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"config-load-faults")){
  const auto before=nor;const auto p=programs,e=erases;
  static size_t seen=0,selected=SIZE_MAX;static bool short_mode=false;static std::vector<size_t> short_positions;
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase phase,const char*){
   if(op!=CheckedStorage::Operation::Read)return CheckedStorage::Fault::None;
   if(!short_mode && phase==CheckedStorage::Phase::Before && seen++==selected)return CheckedStorage::Fault::Fail;
   if(short_mode && phase==CheckedStorage::Phase::After && seen++==selected){
    auto *file=reinterpret_cast<lfs_file_t*>(fs.mlist);
    need(file && file->type==LFS_TYPE_REG,"Config short-read handle");
    short_positions.push_back(lfs_file_tell(&fs,file));
    need(lfs_file_seek(&fs,file,0,LFS_SEEK_END)>=0,"Config short-read seek");
   }
   return CheckedStorage::Fault::None;
  });
  Config saved=Config_init_default;
  need(persistence.LoadConfigChecked(saved)==Persistence::LoadResult::Loaded,"Config census");
  const auto encode=[](const Config &config){size_t n=0;need(pb_get_encoded_size(&n,Config_fields,&config),"Config fault encoded size");Bytes bytes(n);auto stream=pb_ostream_from_buffer(bytes.data(),bytes.size());need(pb_encode(&stream,Config_fields,&config),"Config fault encode");return bytes;};
  const Bytes expected=encode(saved);
  Config sentinel=saved;
  sentinel.rgb_brightness ^= 1;
  const Bytes untouched=encode(sentinel);
  need(untouched!=expected,"failure sentinel differs from stored Config");
  const size_t seams=seen;size_t failed=0,short_failed=0,short_loaded=0;std::vector<size_t> loaded_seams,loaded_positions;
  for(size_t i=0;i<seams;++i){seen=0;selected=i;short_mode=false;
   saved=sentinel;
   const auto result=persistence.LoadConfigChecked(saved);
   need(seen>i,"Config failure reached");need(result==Persistence::LoadResult::StorageFailure,"Config failure disposition");need(encode(saved)==untouched,"failed load preserves caller");++failed;
   no_handles();need(nor==before&&programs==p&&erases==e,"Config fault read-only");
  }
  for(size_t i=0;i<seams;++i){seen=0;selected=i;short_mode=true;short_positions.clear();
   saved=sentinel;
   const auto result=persistence.LoadConfigChecked(saved);
   need(seen>i,"Config short-read reached");
   need(result==Persistence::LoadResult::StorageFailure||result==Persistence::LoadResult::Loaded,"Config short-read disposition");
   need(encode(saved)==(result==Persistence::LoadResult::Loaded ? expected : untouched),"short load publishes only on success");
   if(result==Persistence::LoadResult::StorageFailure)++short_failed;else {++short_loaded;loaded_seams.push_back(i);loaded_positions.push_back(short_positions.at(0));}
   no_handles();need(nor==before&&programs==p&&erases==e,"Config short read-only");
  }
  // These fixture-specific sites are the final CRC body read, final protobuf
  // body read, and the final header read. Each is consumed before the cursor
  // moves and is followed by a seek or close.
  need(loaded_seams==std::vector<size_t>({7,122,123}) &&
       loaded_positions==std::vector<size_t>({221,221,8}),"only already-consumed/rewound reads succeed");
  static size_t target_position=0;static bool partial_hit=false,partial_verified=false;
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase phase,const char*){
   if(op!=CheckedStorage::Operation::Read)return CheckedStorage::Fault::None;
   auto *file=reinterpret_cast<lfs_file_t*>(fs.mlist);
   need(file && file->type==LFS_TYPE_REG,"partial Config handle");
   if(phase==CheckedStorage::Phase::After && partial_hit && !partial_verified){
    need(lfs_file_tell(&fs,file)==lfs_file_size(&fs,file),"exactly one available byte consumed");
    partial_verified=true;return CheckedStorage::Fault::None;
   }
   if(phase==CheckedStorage::Phase::Before && !partial_hit && size_t(lfs_file_tell(&fs,file))==target_position){
    const auto size=lfs_file_size(&fs,file);need(size>0,"partial Config size");
    need(lfs_file_seek(&fs,file,size-1,LFS_SEEK_SET)==size-1,"partial Config seek");
    partial_hit=true;
   }
   return CheckedStorage::Fault::None;
  });
  // Known fixture body has 213 bytes: first, middle and final CRC chunks each
  // request more than one byte. Moving to EOF-1 makes LittleFS return one.
  for(const size_t position : {size_t(8),size_t(104),size_t(200)}){
   target_position=position;partial_hit=false;partial_verified=false;
   saved=sentinel;
   const auto result=persistence.LoadConfigChecked(saved);
   need(partial_hit&&partial_verified&&result==Persistence::LoadResult::StorageFailure,"positive partial CRC read fails");
   need(encode(saved)==untouched,"partial load preserves exact caller bytes");
   no_handles();need(nor==before&&programs==p&&erases==e,"partial load read-only");
  }
  CheckedStorage::SetFaultHook(nullptr);
  std::cout<<"{\"seams\":"<<seams<<",\"failed\":"<<failed<<",\"short_failed\":"<<short_failed<<",\"short_loaded\":"<<short_loaded<<"}\n";
  shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"config-load-work")){
  const auto before=nor;const auto p=programs,e=erases,r=reads;
  static size_t count=0;count=0;
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase phase,const char*){
   if(op==CheckedStorage::Operation::Read&&phase==CheckedStorage::Phase::Before)++count;
   return CheckedStorage::Fault::None;
  });
  Config saved=Config_init_default;const auto result=persistence.LoadConfigChecked(saved);
  CheckedStorage::SetFaultHook(nullptr);
  need(result==Persistence::LoadResult::Loaded,"healthy Config load");
  need(nor==before&&programs==p&&erases==e,"Config load read-only");no_handles();
  std::cout<<"{\"checked_reads\":"<<count<<",\"nor_reads\":"<<reads-r<<"}\n";
  shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"startup-work")){
  // Observe the actual package classifier, including the mounted NOR callbacks.
  // Measure only Begin, after Arduino facade setup and saved Config load.
  Config saved=Config_init_default;
  need(persistence.LoadConfigChecked(saved)==Persistence::LoadResult::Loaded,"load saved Config for classifier benchmark");
  const auto before=nor;const auto before_reads=reads,before_programs=programs,before_erases=erases;
  static size_t operations[unsigned(CheckedStorage::Operation::Enumerate)+1]{};
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind,CheckedStorage::Operation op,CheckedStorage::Phase phase,const char*){
   if(phase==CheckedStorage::Phase::Before)++operations[unsigned(op)];
   return CheckedStorage::Fault::None;
  });
  const auto start=std::chrono::steady_clock::now();
  const bool ready=profile_store.Begin(saved.ultimate_profile_store_incarnation,saved.ultimate_profile_root_format);
  const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
  CheckedStorage::SetFaultHook(nullptr);
  need(ready&&!profile_store.IsReadOnlyRecovery(),"healthy startup required");
  need(nor==before&&programs==before_programs&&erases==before_erases,"benchmark observation must be read-only");
  no_handles();
  std::cout<<"{\"enumerations\":"<<operations[unsigned(CheckedStorage::Operation::Enumerate)]
    <<",\"opens\":"<<operations[unsigned(CheckedStorage::Operation::OpenRead)]
    <<",\"seeks\":"<<operations[unsigned(CheckedStorage::Operation::Seek)]
    <<",\"reads\":"<<operations[unsigned(CheckedStorage::Operation::Read)]
    <<",\"nor_reads\":"<<(reads-before_reads)<<",\"host_us\":"<<us<<"}\n";
  shutdown();return 0;
 }
#if defined(GLYPH_BOOT_PROBE)
 if(!std::strcmp(argv[1],"boot"))return boot_probe::run(argv[3]);
#endif
if (!std::strcmp(argv[1], "brightness")) {
    static Config live;
    need(persistence.LoadConfigChecked(live)==Persistence::LoadResult::Loaded &&
         profile_store.Begin(live.ultimate_profile_store_incarnation,live.ultimate_profile_root_format),
         "load settings");
    const auto &row=live.game_mode_configs[0];
    ProfileStore::Status status;
    need(profile_store.Activate(row.ultimate_profile_id,&status,&row),"activate before save");
    const auto *active=profile_store.ActiveNativeView();
    need(active,"expected native profile");
    const Bytes original(active->body,active->body+active->body_length);
    const auto before=nor;
    const auto level=static_cast<uint8_t>(std::stoul(argv[3]));
    need(profile_selection::RequestBrightness(level) && !profile_selection::Request(1) &&
         !profile_selection::RequestBrightness(level+1),"single menu request");
    need(profile_selection::ServiceBrightness(profile_selection::Pending()) &&
         !profile_selection::Pending() && profile_selection::BrightnessSaved(),"save brightness");
    if (level==live.rgb_brightness) need(before==nor,"redundant brightness write");
    need(profile_selection::Request(1) && !profile_selection::RequestBrightness(0) &&
         !profile_selection::ServiceBrightness(profile_selection::Pending()),"selection priority");
    profile_selection::Complete();
    need(active==profile_store.ActiveNativeView() && live.game_mode_configs[0].ultimate_profile_id==profile_store.ActiveId() &&
         Bytes(active->body,active->body+active->body_length)==original,"active profile changed");
    dump_files(path("namespace.bin"));output(path("after.nor"),nor);no_handles();shutdown();return 0;
}
if (!std::strcmp(argv[1], "select-profile") || !std::strcmp(argv[1], "boot-selected-profile")) {
    need(argc==7,"selection NOR ID OUTDIR BACKEND EXPECTED_RESULT");
    const auto id = std::strtoul(argv[3],nullptr,10);
    const auto backend = static_cast<CommunicationBackendId>(std::strtoul(argv[5],nullptr,10));
    const bool expected = std::atoi(argv[6]) != 0;
    static Config live;
    need(persistence.LoadConfigChecked(live)==Persistence::LoadResult::Loaded,"load exact durable Config");
    const bool ready = profile_store.Begin(live.ultimate_profile_store_incarnation,live.ultimate_profile_root_format);
    profile_selection::Prepare(live,profile_store,backend);
    profile_selection::Target targets[30]{};
    const auto count = profile_selection::BuildTargets(live,profile_store,backend,targets,30);
    std::ofstream list(path("targets.txt"));
    for(size_t i=0;i<count;++i)list<<targets[i].profile_id<<" "<<unsigned(targets[i].mode_index)<<"\n";
    list.close();
    const auto before=nor;
    if (!std::strcmp(argv[1],"select-profile")) {
        size_t mode=0,route=0;
        if (std::getenv("GLYPH_TEST_SNAPSHOTS")) CheckedStorage::SetFaultHook(snapshot);
        auto result=profile_selection::Persist(persistence,profile_store,ConfigWriteCandidate(),backend,id,
                                               SIZE_MAX,mode,route);
        CheckedStorage::SetFaultHook(nullptr);
        need((result==ModeDestinationResult::Saved)==expected,"checked selection disposition");
        need(expected || before==nor,"refusal made no writes");
        need(!profile_store.ActiveId(),"selection made no live activation");
    } else {
        need(ready,"fresh process normal boot");
        const auto route=profile_selection::IsUsb(backend)?live.default_usb_backend_config:live.default_backend_config;
        need(route && route<=live.communication_backend_configs_count,"checked durable route");
        const auto &saved=live.communication_backend_configs[route-1];
        need(saved.backend_id==backend && saved.default_mode_config &&
             saved.default_mode_config<=live.game_mode_configs_count,"exact durable destination");
        need(profile_selection::Prepared(saved.default_mode_config-1,backend)==expected,
             "checked startup eligibility");
        if(!expected) {
            need(!profile_store.ActiveId() && before==nor,"unsupported startup stayed inactive");
            dump_files(path("namespace.bin"));output(path("after.nor"),nor);no_handles();shutdown();return 0;
        }
        const auto &row=live.game_mode_configs[saved.default_mode_config-1];
        volatile uint32_t scratch[3]={route,saved.default_mode_config,kCommittedModeDestination};
        CommunicationBackendConfig consumed{};
        need(consume_committed_mode_destination(scratch,true,live,consumed) && consumed.backend_id==backend &&
             consumed.default_mode_config==saved.default_mode_config && scratch[2]==0,"single-use reboot destination");
        ProfileStore::Status status{};
        const auto *wrapper=profile_store.Activate(row.ultimate_profile_id,&status);
        need(row.ultimate_profile_id==id && profile_store.ActiveId()==id && wrapper &&
             status==ProfileStore::Status::Ok && profile_store.ActiveNativeView() &&
             ultimate_native::ContextMatches(*profile_store.ActiveNativeView(),row),"active native identity and exact preprocessing");
        const auto &view=*profile_store.ActiveNativeView();
        output(path("active-native.bin"),Bytes(view.body,view.body+view.body_length));
        need(before==nor,"boot and activation made no writes");
    }
    dump_files(path("namespace.bin"));output(path("after.nor"),nor);no_handles();shutdown();return 0;
}
if(!std::strcmp(argv[1],"migration-diagnostic")){
 const auto before=nor;const auto p=programs,e=erases;
 static size_t seen,selected;seen=0;selected=std::strtoull(argv[3],nullptr,10);
 const auto fault=[](CheckedStorage::Kind,CheckedStorage::Operation,CheckedStorage::Phase,const char*){
  return seen++==selected?CheckedStorage::Fault::Fail:CheckedStorage::Fault::None;
 };
 CheckedStorage::SetFaultHook(fault);BeginClassifierOwner();
 auto &reader=PackageReader(profile_store,persistence);package_storage::ClassifyNamespaceInto(reader,PackageOwners());
 const auto result=PackageWorkspace().classification;const bool failed=reader.ObservationFailed();
 EndClassifierOwner();CheckedStorage::SetFaultHook(nullptr);no_handles();
 need(nor==before&&programs==p&&erases==e,"migration diagnostic zero NOR mutation");
 if(failed)need(result.write_fenced&&!std::strcmp(result.diagnostic,"checked I/O uncertainty"),"I/O uncertainty dominates semantic reason");
 std::ofstream out(path("classification.json"));
 out<<"{\"logical\":"<<unsigned(result.logical)<<",\"floor\":"<<unsigned(result.floor)<<",\"write_fenced\":"<<result.write_fenced
 <<",\"incarnation\":"<<result.incarnation<<",\"generation\":"<<result.generation<<",\"package_sequence\":"<<result.package_sequence
 <<",\"high_token\":"<<result.high_token<<",\"diagnostic\":\""<<result.diagnostic<<"\",\"seams\":"<<seen<<",\"observation_failed\":"<<failed<<"}\n";
 dump_files(path("namespace.bin"));output(path("after.nor"),nor);summary(true,true,0);shutdown();return 0;
}
if(!std::strcmp(argv[1],"historical-classifier-faults")){
 const auto before=nor;const auto p=programs,e=erases;
 static size_t seen,selected;seen=0;selected=SIZE_MAX;
 const auto fault=[](CheckedStorage::Kind,CheckedStorage::Operation,CheckedStorage::Phase,const char *path){
  if(!path||(std::strcmp(path,"/config.bin")&&std::strcmp(path,"/config-v2.bin")&&std::strcmp(path,"config.bin")&&std::strcmp(path,"config-v2.bin")))return CheckedStorage::Fault::None;
  return seen++==selected?CheckedStorage::Fault::Fail:CheckedStorage::Fault::None;
 };
 const auto classify=[&](bool healthy){
  BeginClassifierOwner();auto &reader=PackageReader(profile_store,persistence);
  package_storage::ClassifyNamespaceInto(reader,PackageOwners());
  need(PackageWorkspace().classification.write_fenced!=healthy,"historical classifier fault preserves fence");
  if(!healthy)need(reader.ObservationFailed(),"historical classifier fault sticky uncertainty");
  EndClassifierOwner();no_handles();need(nor==before&&programs==p&&erases==e,"classifier fault observation write-free");
 };
 CheckedStorage::SetFaultHook(fault);classify(true);const auto seams=seen;
 for(size_t i=0;i<seams;++i){seen=0;selected=i;classify(false);need(seen>i,"historical classifier fault reached");}
 CheckedStorage::SetFaultHook(nullptr);
 std::ofstream out(path("historical-classifier-faults.json"));out<<"{\"seams\":"<<seams<<",\"unchanged\":true,\"programs\":0,\"erases\":0}\n";
 shutdown();return 0;
}
// Snapshot actual activation and copied prepared runtime facts. Metadata is not
// decoded here; production storage must split it before native activation.
if(!std::strcmp(argv[1],"native-snapshot") || !std::strcmp(argv[1],"native-requires-migration")) {
 need(argc==5,"native-snapshot NOR ID OUTPUT");
 Config saved=Config_init_default;
 need(persistence.LoadConfigChecked(saved)==Persistence::LoadResult::Loaded,"runtime snapshot Config");
 const auto before=nor;const auto p=programs,e=erases;
 need(profile_store.Begin(saved.ultimate_profile_store_incarnation,saved.ultimate_profile_root_format),"runtime snapshot boot");
 ProfileStore::Status status;
 const uint32_t id=uint32_t(std::stoul(argv[3]));
 const GameModeConfig *row=nullptr;
 for(size_t i=0;i<saved.game_mode_configs_count;++i)
     if(saved.game_mode_configs[i].ultimate_profile_id==id) { row=&saved.game_mode_configs[i];break; }
 const UltimateProfile *active=profile_store.Activate(id,&status,row);
 if(!std::strcmp(argv[1],"native-requires-migration")) {
     need(row && !active && status==ProfileStore::Status::MigrationRequired &&
          !profile_store.ActiveId() && !profile_store.ActiveNativeView(),"unsupported runtime activation");
     need(nor==before && programs==p && erases==e,"unsupported activation byte preservation");
     no_handles();shutdown();return 0;
 }
 need(active && status==ProfileStore::Status::Ok,"runtime snapshot activate");
 const auto *view=profile_store.ActiveNativeView();need(view&&view->valid,"runtime snapshot native view");
 ultimate_native::OwnedProgram copied;
 need(ultimate_native::CopyProgram(*view,copied,1),"actual prepared program copy");
 Bytes snapshot(copied.body,copied.body+copied.view.body_length);
 const auto &v=copied.view;
 for(auto x:v.condition_token_offsets)append_word(snapshot,x);
 for(auto x:v.all_counts)append_word(snapshot,x);
 for(auto x:v.any_counts)append_word(snapshot,x);
 for(auto x:v.none_counts)append_word(snapshot,x);
 const uint32_t fields[]={v.body_length,v.table_offset,v.source_offset,v.rule_offset,v.binding_offset,v.effect_offset,v.mask_offset,
  v.ls_digital_gate,v.rs_digital_gate,v.dpad_gate,v.condition_count,v.effect_count,v.dpad_flags,v.engine_abi,uint32_t(v.valid)};
 for(auto x:fields)append_word(snapshot,x);
 snapshot.insert(snapshot.end(),v.body_digest,v.body_digest+32);
 output(argv[4],snapshot);need(nor==before&&programs==p&&erases==e,"activation metadata observation is read-only");
 no_handles();shutdown();return 0;
}
// Real package transport over the existing mounted NOR fixture.
// Uses real ConfiguratorBackend, PacketIO, Persistence, ProfileStore and mounted NOR.
if(!std::strcmp(argv[1],"transport")||!std::strcmp(argv[1],"management-transport")||!std::strcmp(argv[1],"recovery-transport")||!std::strcmp(argv[1],"runtime-transport")||!std::strcmp(argv[1],"local-fence-transport")||!std::strcmp(argv[1],"status-read-failure-transport")){
 bool recovery=!std::strcmp(argv[1],"recovery-transport");
 const bool management=!std::strcmp(argv[1],"management-transport");
 const bool interactive=management&&!std::strcmp(argv[3],"-");
 const auto initial_nor=nor;
 need(argc==5||(management&&argc==6),"transport NOR REQUESTS OUTDIR [ACTIVE_ID]");
 Config saved=Config_init_default;
 need(persistence.LoadConfigChecked(saved)==Persistence::LoadResult::Loaded,"transport saved Config load");
 if(recovery) {
  profile_store.BeginRecovery(saved.ultimate_profile_store_incarnation,saved.ultimate_profile_root_format);
  need(persistence.ReconcileConfig(ConfigWriteCandidate())==Persistence::SaveResult::Uncertain,"fenced/prior reconciliation cannot establish authority");
 } else {
  const bool ready=profile_store.Begin(saved.ultimate_profile_store_incarnation,saved.ultimate_profile_root_format);
  if(management && (!ready||profile_store.IsReadOnlyRecovery())) {
   const auto state=initialize_recovery(persistence,profile_store,saved,ConfigWriteCandidate(),validate_glyph_config);
   need(state.storage_available&&!state.config_invalid,"management reboot exposes exact Config");
   recovery=true;
  } else need(ready,"normal package-aware startup");
 }
 need(nor==initial_nor,"all startup Config observation is read-only");
 if(management && argc==6) {
  const auto id=uint32_t(std::stoul(argv[5]));
  const GameModeConfig *row=nullptr;
  for(size_t i=0;i<saved.game_mode_configs_count;++i)
   if(saved.game_mode_configs[i].ultimate_profile_id==id)row=&saved.game_mode_configs[i];
  ProfileStore::Status status;
  need(row&&profile_store.Activate(id,&status,row)&&status==ProfileStore::Status::Ok,"active management precondition");
 }
 if(!std::strcmp(argv[1],"runtime-transport"))PackageStorageFence::Fence();
 if(!std::strcmp(argv[1],"local-fence-transport")) {
  static bool hit=false;
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind kind,CheckedStorage::Operation op,CheckedStorage::Phase when,const char*) {
   if(!hit && kind==CheckedStorage::Kind::Config && op==CheckedStorage::Operation::Write && when==CheckedStorage::Phase::After) {
    hit=true;return CheckedStorage::Fault::LostAcknowledgement;
   }return CheckedStorage::Fault::None;
  });
  auto &proposal=ConfigWriteCandidate();proposal=saved;proposal.rgb_brightness^=1;
  need(!persistence.SaveConfig(proposal)&&hit&&persistence.IsConfigMutationFenced(),"actual Config publication uncertainty");
  CheckedStorage::SetFaultHook(nullptr);
  const auto after_failure=nor;
  need(persistence.ReconcileConfig(proposal)==Persistence::SaveResult::Uncertain && persistence.IsConfigMutationFenced(),"package fence prevents false local clearance");
  need(nor==after_failure,"uncertain reconciliation is read-only");
 }
 if(!std::strcmp(argv[1],"status-read-failure-transport")) {
  CheckedStorage::SetFaultHook([](CheckedStorage::Kind kind,CheckedStorage::Operation op,CheckedStorage::Phase when,const char*) {
   return kind==CheckedStorage::Kind::Config && op==CheckedStorage::Operation::Read && when==CheckedStorage::Phase::Before ? CheckedStorage::Fault::Fail : CheckedStorage::Fault::None;
  });
 }
 const auto active_id=profile_store.ActiveId();
 const auto *active_profile=profile_store.ActiveProfile();
 const auto *active_native=profile_store.ActiveNativeView();
 uint8_t active_digest[32]{};
 if(active_native)std::memcpy(active_digest,active_native->body_digest,32);
 VectorStream duplex;
 if(!interactive)for(const auto &request:requests(argv[3])){
  packetio::COBSPrint packet(duplex);
  need(!management||!request.empty(),"management command byte");
  const auto command=management?request.front():uint8_t(CMD_PROFILE_STORE);
  const size_t offset=management?1:0;
  need(packet.write(command)==1&&packet.write(request.data()+offset,request.size()-offset)==request.size()-offset&&packet.end(),"real PacketIO request framing");
 }
 duplex.input=std::move(duplex.output);duplex.output.clear();
 output(path("requests.cobs"),duplex.input);
 InputState inputs{};ConfiguratorBackend backend(inputs,nullptr,0,saved,duplex);
 if(recovery)backend.SetRecoveryState(false,true);
 const auto before=nor;const auto p=programs,e=erases;
 if(management && std::getenv("GLYPH_TEST_SNAPSHOTS")) CheckedStorage::SetFaultHook(snapshot);
 // Test USB adapter: a line holds one complete hex-encoded COBS frame.
 // Keep one live Configurator and the real LittleFS image until stdin closes.
 if (interactive) {
  std::string line;
  while (std::getline(std::cin,line)) {
   need(!line.empty() && line.size()<=17000 && !(line.size()%2),"host frame size");
   duplex.input.clear(); duplex.output.clear(); duplex.position=0;
   for (size_t j=0;j<line.size();j+=2)
    duplex.input.push_back(uint8_t(std::stoul(line.substr(j,2),nullptr,16)));
   for (size_t guard=0;duplex.position<duplex.input.size();++guard) {
    need(guard<duplex.input.size()+8,"bounded interactive pump");backend.SendReport();
   }
   static const char digits[]="0123456789abcdef";
   for (uint8_t b:duplex.output)std::cout<<digits[b>>4]<<digits[b&15];
   std::cout<<std::endl;
  }
 }
 for(size_t guard=0;duplex.position<duplex.input.size();++guard){
  need(guard<duplex.input.size()+8,"bounded transport pump");backend.SendReport();
 }
 need(profile_store.ActiveId()==active_id&&profile_store.ActiveProfile()==active_profile,"package transport cannot activate/reload profile");
 const auto *after_native=profile_store.ActiveNativeView();
 need(after_native==active_native && (!after_native||!std::memcmp(active_digest,after_native->body_digest,32)),
      "package transport cannot replace the running native program");
 CheckedStorage::SetFaultHook(nullptr);
 no_handles();output(path("responses.cobs"),duplex.output);
 // Emit both snapshots; Python asserts byte-exact equality after successful
 // CREATE and unchanged original saved bytes for pure malformed/drop controls.
 const auto encode=[](const Config &config){size_t n=0;need(pb_get_encoded_size(&n,Config_fields,&config),"saved Config size");Bytes raw(n);auto stream=pb_ostream_from_buffer(raw.data(),raw.size());need(pb_encode(&stream,Config_fields,&config),"saved Config encode");return raw;};
 output(path("saved-config.pb"),encode(saved));
 dump_files(path("namespace.bin"));output(path("after.nor"),nor);
 std::ofstream report(path("transport.json"));report<<"{\"programs\":"<<programs-p<<",\"erases\":"<<erases-e<<",\"unchanged\":"<<(nor==before?"true":"false")<<",\"active_id\":"<<active_id<<",\"active_unchanged\":true,\"no_handles\":true}\n";
 shutdown();return 0;
}

 if(!std::strcmp(argv[1],"execute")||!std::strcmp(argv[1],"wide-execute")){
  need(argc==6||argc==7,"execute NOR REQUEST OUTDIR FAULT_INDEX(-1none) [ACTIVE_ID]");target=std::strtoll(argv[5],nullptr,10);const auto bytes=input(argv[3]);
  glyph_package::EnvelopePhase header{};need(glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),header),"canonical CREATE fixture");const auto inc=header.request.expected_store_incarnation;const auto token=header.request.request_token;const auto protocol=header.request.protocol_version;uint8_t semantic[32];need(PackageCreateDigest(header,semantic),"independent query identity preparation");header.Release();
  const auto boot=nor;profile_store.Begin(inc,0);need(nor==boot,"ordinary creation boot readonly");
  if(argc==7){ProfileStore::Status status{};need(profile_store.Activate(std::strtoul(argv[6],nullptr,10),&status)&&status==ProfileStore::Status::Ok,"execute active precondition");}
  CheckedStorage::SetFaultHook(hook);trace_enabled=true;PackageResponse result{};need(dispatch(bytes,result,!std::strcmp(argv[1],"wide-execute")),"package dispatch");trace_enabled=false;CheckedStorage::SetFaultHook(nullptr);response(result,"response");
  if(fault_hit){const auto after_error=nor;const auto p=programs,e=erases;
   need(PackageStorageFence::MutationFenced(),"every admitted publication failure remains same-boot fenced");
   PackageEnvelope query=PackageEnvelope_init_zero;query.protocol_version=protocol;query.request_token=token;query.operation=PackageOperation_QUERY_PACKAGE;query.expected_store_incarnation=inc;query.has_expected_digest=true;std::memcpy(query.expected_digest,semantic,32);PackageResponse observed{};need(dispatch(encoded_envelope(query),observed),"sameboot QUERY after failure");need(observed.write_fenced&&observed.storage_floor==PackageStorageFloor_FLOOR_UNRESOLVED,"sameboot QUERY cannot clear a sticky fence");response(observed,"sameboot-query");
   PackageEnvelope status=PackageEnvelope_init_zero;status.protocol_version=protocol;status.request_token=1;status.operation=PackageOperation_PACKAGE_STATUS;need(dispatch(encoded_envelope(status),observed),"sameboot STATUS after failure");need(observed.status==ProfileStoreStatus_PROFILE_STORE_COMMIT_UNKNOWN&&observed.logical==PackageLogicalDisposition_LOGICAL_NONE&&observed.write_fenced&&observed.storage_floor==PackageStorageFloor_FLOOR_UNRESOLVED,"sameboot STATUS cannot clear sticky fence");response(observed,"sameboot-status");
   need(nor==after_error&&programs==p&&erases==e,"sameboot failure inspection is write-free");}
  trace();output(path("unwound.nor"),nor);dump_files(path("namespace.bin"));
  const bool unchanged=!fault_hit||cut==nor;summary(unchanged,false,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"preflight-recheck")){
  need(argc==7,"preflight-recheck NOR CREATE OUTDIR PATH before|after|drift");
  const auto baseline=nor;UnderreportedStorage storage;storage.final_recheck=true;ProfileStore observed(&storage);
  const auto bytes=input(argv[3]);glyph_package::EnvelopePhase phase{};need(glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),phase),"recheck input");
  observed.Begin(phase.request.expected_store_incarnation,0);storage.geometry_called=false;recheck_armed=false;recheck_hit=false;recheck_path=argv[5];
  recheck_drift=!std::strcmp(argv[6],"drift");recheck_when=!std::strcmp(argv[6],"before")?CheckedStorage::Phase::Before:CheckedStorage::Phase::After;
  need(!recheck_drift||std::strcmp(recheck_path,"/config-v2.bin"),"positive destination drift targets root chunk only");
  CheckedStorage::SetFaultHook(recheck_hook);PackageResponse result{};need(observed.DispatchPackage(phase,result),"recheck dispatch");CheckedStorage::SetFaultHook(nullptr);
  need(storage.geometry_called&&recheck_hit,"final recheck fault/drift reached after fresh geometry");
  need(result.status==(recheck_drift?ProfileStoreStatus_PROFILE_STORE_CONFLICT:ProfileStoreStatus_PROFILE_STORE_COMMIT_UNKNOWN),"positive changed baseline is conflict; IO uncertainty is unavailable");
  need(!result.profile_id&&!result.profile_revision&&!result.has_row_index&&!result.has_semantic_digest&&!result.has_config_sha&&!result.has_record_sha&&!result.record_publication_generation,"preflight refusal has no receipt");
  need(nor==baseline&&programs==0&&erases==0,"preflight recheck refusal is zero-write: unchanged="+std::to_string(nor==baseline)+" programs="+std::to_string(programs)+" erases="+std::to_string(erases));
  no_handles();response(result,"response");dump_files(path("namespace.bin"));output(path("unwound.nor"),nor);summary(true,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"underreported")){
  const auto baseline=nor;UnderreportedStorage storage;ProfileStore observed(&storage);auto bytes=input(argv[3]);glyph_package::EnvelopePhase phase{};need(glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),phase),"underreported input");observed.Begin(phase.request.expected_store_incarnation,0);storage.geometry_called=false;PackageResponse result{};trace_enabled=true;CheckedStorage::SetFaultHook(hook);need(observed.DispatchPackage(phase,result),"underreported source dispatch");trace_enabled=false;CheckedStorage::SetFaultHook(nullptr);response(result,"response");trace();dump_files(path("namespace.bin"));output(path("unwound.nor"),nor);need(storage.geometry_called,"underreported capacity probe actually reached");need(nor==baseline&&programs==0&&erases==0&&events.empty(),"used below observed logical byte sum refuses before any publication");summary(true,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"digest")){
  auto bytes=input(argv[3]);glyph_package::EnvelopePhase phase{};need(glyph_package::DecodeCanonicalRequest(bytes.data(),bytes.size(),phase),"canonical digest input");uint8_t digest[32];need(PackageCreateDigest(phase,digest),"source token-zero digest");output(path("digest.bin"),Bytes(digest,digest+32));phase.Release();summary(true,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"fallback")){
  const std::string kind=argv[3];const auto baseline=nor;FallbackBacking backing;backing.items["/d"]={2};uint8_t value=1;
  profile_store.BeginRecovery(0,0);
  if(kind=="unresolved")PackageStorageFence::Classify(PackageStorageFence::Classification::Unresolved);
  else if(kind=="unsupported")PackageStorageFence::Classify(PackageStorageFence::Classification::Unsupported);
  else if(kind!="unscoped")need(PackageStorageFence::BeginWrite(&backing,kind=="package-helper"?PackageStorageFence::WriteKind::Package:PackageStorageFence::WriteKind::Legacy,kind=="wrong-token"?8:7,fallback_authorize,nullptr),"test bounded scope");
  if(kind=="package-helper"||kind=="revoked-helper"){
   backing.revoke_after_write=kind=="revoked-helper";
   need(!ProfileStoreAtomicCommit::ReplaceInactiveRoot(backing,"/t","/d",&value,1,[](void*,const uint8_t*,size_t){return true;},nullptr),"historical delete helper must fail closed");
   need(backing.writes==(kind=="revoked-helper"?1u:0u)&&backing.removes==0&&backing.renames==0&&backing.items.at("/d")==Bytes{2},"helper denies package scope/rechecks revoked authority before destructive destination mutation");
  }else{
   const char *temporary=kind=="wrong-path"?"/foreign":"/t";
   need(!backing.CheckedWrite(temporary,&value,1,CheckedStorage::Kind::Record)&&!backing.CheckedRename(temporary,"/d",CheckedStorage::Kind::Record)&&!backing.CheckedRemove(kind=="wrong-path"?"/foreign":"/d"),"fallback adapters require matching exact scope");
   need(!ProfileStoreAtomicCommit::ReplaceInactiveRoot(backing,temporary,"/d",&value,1,[](void*,const uint8_t*,size_t){return true;},nullptr),"atomic helper requires matching legacy scope");
   need(backing.writes==0&&backing.removes==0&&backing.renames==0,"denied lower fallback has zero effects");}
  need(nor==baseline&&programs==0&&erases==0,"fallback negatives cannot reach NOR");summary(true,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"probe-save")){
  const std::string kind=argv[3];const auto baseline=nor;need(profile_store.Begin(42,3),"managed proposal boot");auto &proposal=ConfigWriteCandidate();need(persistence.LoadConfigChecked(proposal)==Persistence::LoadResult::Loaded,"managed proposal load");
  if(kind=="migration")proposal.ultimate_profile_migration_receipt[0]^=1;
  else {proposal.profile_reference_token=700;Sha256 hash;hash.Update("invalidG6",9);hash.Final(proposal.profile_reference_digest);proposal.profile_reference_result_id=UINT32_MAX;proposal.profile_reference_result_store_generation=UINT32_MAX;proposal.profile_reference_result_mode_index=0;}
  need(!persistence.SaveConfig(proposal),"public Config save rejects invalid managed receipt tuple");need(nor==baseline&&programs==0&&erases==0,"invalid receipt proposal zero-write");dump_files(path("namespace.bin"));output(path("after.nor"),nor);summary(true,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"management-raw-create")){
  need(argc==5,"management-raw-create NOR NATIVE_CREATE OUTDIR");
  const auto source=input(argv[3]);
  glyph_package::EnvelopePhase request{};
  need(glyph_package::DecodeCanonicalRequest(source.data(),source.size(),request),"raw create payload fixture");
  need(profile_store.Begin(request.request.expected_store_incarnation,3),"management receipt boots before raw create");
  UltimateProfile profile=UltimateProfile_init_default;
  profile.schema_version=5;
  ultimate_native::PayloadLease lease;
  lease.bytes=request.native.bytes;lease.size=request.native.size;lease.live=true;
  ultimate_native::Bind(profile,lease);
  const auto token=profile_store.LastTransactionToken()+1;
  ProfileStore::TransactionIdentity identity{};
  identity.token=token;
  Sha256 digest;digest.Update("raw-compatibility",17);digest.Final(identity.digest);
  need(profile_store.Create(profile,"Raw compatibility",17,identity).status==ProfileStore::Status::Ok,
       "raw create preserves management receipt and managed inventory");
  lease.Release();profile.native_payload={};request.Release();
  no_handles();dump_files(path("namespace.bin"));output(path("after.nor"),nor);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"regress")){
  need(argc==5,"regress NOR NATIVE_CREATE OUTDIR");auto source=input(argv[3]);glyph_package::EnvelopePhase request{};need(glyph_package::DecodeCanonicalRequest(source.data(),source.size(),request),"native regression input");need(profile_store.Begin(request.request.expected_store_incarnation,3),"healthy managed regression boot");
  uint32_t raw_id=0,raw_revision=0;for(size_t i=0;i<profile_store.Count();++i){const auto &entry=*profile_store.EntryAt(i);if(!entry.managed_format){raw_id=entry.id;raw_revision=entry.revision;}}
  need(raw_id&&raw_revision,"existing unmanaged raw regression record");
  UltimateProfile profile=UltimateProfile_init_default;profile.schema_version=5;ultimate_native::PayloadLease lease;lease.bytes=request.native.bytes;lease.size=request.native.size;lease.live=true;ultimate_native::Bind(profile,lease);
  auto identity=[](uint64_t token,const char *label){ProfileStore::TransactionIdentity id;id.token=token;Sha256 hash;hash.Update(label,std::strlen(label));hash.Final(id.digest);return id;};
  uint32_t managed_id=0,managed_revision=0;
  for(size_t i=0;i<profile_store.Count();++i){const auto &entry=*profile_store.EntryAt(i);if(entry.managed_format){managed_id=entry.id;managed_revision=entry.revision;break;}}
  need(managed_id&&managed_revision,"managed target denial fixture");
  const auto protected_nor=nor;const auto protected_programs=programs,protected_erases=erases;
  const auto protected_generation=profile_store.Generation();const auto protected_count=profile_store.Count();
  auto denied=[&](const ProfileStore::TransactionResult &result,const char *label){
   need(result.status==ProfileStore::Status::ReadOnlyRecovery,std::string("managed mutation denied: ")+label);
   need(nor==protected_nor&&programs==protected_programs&&erases==protected_erases,"managed denial has zero storage effects");
   need(profile_store.Generation()==protected_generation&&profile_store.Count()==protected_count&&!PackageStorageFence::MutationFenced(),"managed denial preserves healthy namespace and identity");no_handles();
  };
  denied(profile_store.Update(managed_id,profile,managed_revision,identity(550,"forbidden update")),"update");
  denied(profile_store.Duplicate(managed_id,managed_revision,"Forbidden copy",1,identity(551,"forbidden duplicate")),"duplicate");
  denied(profile_store.Rename(managed_id,"Forbidden name",profile_store.Generation(),identity(552,"forbidden rename")),"rename");
  denied(profile_store.Reorder(managed_id,123,profile_store.Generation(),identity(553,"forbidden reorder")),"reorder");
  denied(profile_store.Delete(managed_id,profile_store.Generation(),0,identity(554,"forbidden delete")),"delete");
  {std::ofstream proof(path("managed-denials.json"));proof<<"{\"cases\":5,\"zero_write\":true,\"namespace_healthy\":true}\n";}
  auto check=[&](const ProfileStore::TransactionResult &result,const char *label){need(result.status==ProfileStore::Status::Ok,std::string("raw ")+label);need(!PackageStorageFence::MutationFenced(),"allowed raw mutation keeps managed namespace healthy");no_handles();dump_files(path(std::string(label)+".namespace.bin"));};
  check(profile_store.Update(raw_id,profile,raw_revision,identity(600,"update")),"update");++raw_revision;
  auto duplicated=profile_store.Duplicate(raw_id,raw_revision,"Raw duplicate",1,identity(601,"duplicate"));check(duplicated,"duplicate");
  check(profile_store.Rename(raw_id,"Renamed raw",profile_store.Generation(),identity(602,"rename")),"rename");
  check(profile_store.Reorder(raw_id,123,profile_store.Generation(),identity(603,"reorder")),"reorder");
  check(profile_store.Delete(duplicated.id,profile_store.Generation(),0,identity(604,"delete")),"delete");
  check(profile_store.Rename(raw_id,"Final raw",profile_store.Generation(),identity(605,"advance")),"advance");
  need(profile_store.CollectGarbage()==ProfileStore::Status::Ok,"allowed raw GC");dump_files(path("gc.namespace.bin"));
  lease.Release();profile.native_payload={};request.Release();
  auto &proposal=ConfigWriteCandidate();need(persistence.LoadConfigChecked(proposal)==Persistence::LoadResult::Loaded,"actual ordinary Config load");const auto generation=persistence.ConfigGeneration(proposal);
  proposal.game_mode_configs[0].ultimate_profile_id=raw_id;proposal.game_mode_configs[0].ultimate_profile_engine=1;proposal.profile_reference_token=700;auto receipt=identity(700,"G6 reference");std::memcpy(proposal.profile_reference_digest,receipt.digest,32);proposal.profile_reference_result_id=raw_id;proposal.profile_reference_result_store_generation=profile_store.Generation();proposal.profile_reference_result_mode_index=0;
  const auto before=nor;
  need(persistence.SaveConfigIfGenerationMatches(proposal,generation^1)==Persistence::SaveResult::Conflict,"stale ordinary generation guard");
  const char original=proposal.game_mode_configs[1].name[0];proposal.game_mode_configs[1].name[0]='X';need(!profile_store.BeginOrdinaryConfigWrite(proposal),"managed row exact bytes guarded");proposal.game_mode_configs[1].name[0]=original;
  if(proposal.rgb_configs_count){proposal.rgb_configs[0].default_color^=1;need(!profile_store.BeginOrdinaryConfigWrite(proposal),"owned RGB exact bytes guarded");proposal.rgb_configs[0].default_color^=1;}
  proposal.game_mode_configs[0].ultimate_profile_id=1;need(!profile_store.BeginOrdinaryConfigWrite(proposal),"G6 cannot point foreign row at managed record");proposal.game_mode_configs[0].ultimate_profile_id=raw_id;
  proposal.profile_reference_token=100;need(!profile_store.BeginOrdinaryConfigWrite(proposal),"G6 cannot reuse package token");proposal.profile_reference_token=700;
  proposal.profile_reference_result_id=UINT32_MAX;proposal.profile_reference_result_store_generation=UINT32_MAX;need(!persistence.SaveConfig(proposal),"public SaveConfig denies impossible G6 ID/generation");proposal.profile_reference_result_id=raw_id;proposal.profile_reference_result_store_generation=profile_store.Generation();
  proposal.game_mode_configs[0].ultimate_profile_id=UINT32_MAX;proposal.profile_reference_result_id=UINT32_MAX;need(!persistence.SaveConfig(proposal),"public SaveConfig denies nonexistent unmanaged G6 ID");proposal.game_mode_configs[0].ultimate_profile_id=raw_id;proposal.profile_reference_result_id=raw_id;
  need(nor==before,"all ordinary candidate guard refusals zero-write");
  need(persistence.SaveConfigIfGenerationMatches(proposal,generation)==Persistence::SaveResult::Saved,"actual allowed G6 save");need(profile_store.ValidateCompactReceipt(proposal),"managed receipt survives ordinary G6 publication");dump_files(path("g6.namespace.bin"));output(path("after.nor"),nor);summary(false,true,0);shutdown();return 0;
 }
 if(!std::strcmp(argv[1],"inspect")){
  const auto baseline=nor;const auto p=programs,e=erases;profile_store.BeginRecovery(0,0);need(nor==baseline&&programs==p&&erases==e,"reboot must not mutate NOR");
  const auto all=requests(argv[3]);bool hidden=true;size_t count=0;PackageResponse target_result{};
  for(const auto &bytes:all){PackageResponse result{};const bool admitted=dispatch(bytes,result);need(admitted,"inspection request canonical");if(!count)target_result=result;response(result,"query-"+std::to_string(count++));
   if(result.has_row_index&&(result.logical==PackageLogicalDisposition_INCOMPLETE||result.logical==PackageLogicalDisposition_PROVEN_ABORTED||result.write_fenced)){
    hidden_id(result.profile_id);
   }
   need(nor==baseline&&programs==p&&erases==e,"every reboot/query/re-entry has zero persistent writes");
  }
  if(argc>=6&&(target_result.write_fenced||target_result.profile_id)){
   auto original=input(argv[5]);PackageResponse result{};need(dispatch(original,result),"explicit exact CREATE re-entry");response(result,"reentry-0");++reentries;
   need(nor==baseline&&programs==p&&erases==e,"accepted/uncertain CREATE cannot repeat publication after restart");
   glyph_package::EnvelopePhase candidate{};need(glyph_package::DecodeCanonicalRequest(original.data(),original.size(),candidate),"re-entry fixture");
   candidate.request.request_token+=1;need(candidate.request.request_token,"test token overflow");
   auto fresh=encoded_envelope(candidate.request);need(dispatch(fresh,result),"fresh token against retained reservation/stale guards");response(result,"reentry-1");++reentries;
   need(nor==baseline&&programs==p&&erases==e,"new token cannot reuse pending ID or bypass stale guards");
   if(target_result.write_fenced){
    if(argc>=7)hidden_id(std::strtoul(argv[6],nullptr,10));
    UltimateProfile proposed=UltimateProfile_init_default;proposed.schema_version=5;ultimate_native::PayloadLease lease;lease.bytes=candidate.native.bytes;lease.size=candidate.native.size;lease.live=true;ultimate_native::Bind(proposed,lease);
    ProfileStore::TransactionIdentity identity;identity.token=candidate.request.request_token+1;identity.digest[0]=1;
    need(profile_store.Create(proposed,"forbidden raw",0,identity).status!=ProfileStore::Status::Ok,"raw writer cannot bypass pending package fence");lease.Release();proposed.native_payload={};
    need(nor==baseline&&programs==p&&erases==e,"raw refusal consumes no ID/token/storage");
   }
   candidate.Release();}
  {const uint8_t byte=1;need(!CheckedStorage::WriteFile("/intruder.tmp",&byte,1,CheckedStorage::Kind::Record),"direct checked writer needs exact admitted scope");need(nor==baseline&&programs==p&&erases==e,"unscoped writer has zero program/erase");}
  dump_files(path("namespace.bin"));output(path("after.nor"),nor);summary(true,hidden,count);shutdown();return 0;
 }
 throw std::runtime_error("unknown mode");
 }catch(const std::exception &e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}
