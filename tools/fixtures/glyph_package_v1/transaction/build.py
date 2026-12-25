#!/usr/bin/env python3
"""Compile actual candidate source with the pinned LittleFS NOR test mount."""
from pathlib import Path
import argparse,hashlib,json,os,re,subprocess,sys

def package_admission_sources(repo):
 repo=Path(repo)
 return {repo/'src/modes/UltimateNativeProfile.cpp',
         repo/'src/modes/UltimateBundleAdmission.inc',
         repo/'include/modes/UltimateNativeProfile.hpp',repo/'HAL/pico/src/core/ProfileStore.cpp',* (repo/'HAL/pico/src/core').glob('ProfileStore*.inc')}

def verify_build(repo,out):
 repo=Path(repo).resolve();out=Path(out).resolve()
 manifest=json.loads((out/'source-manifest.json').read_text())
 for p in package_admission_sources(repo):
  if str(p.relative_to(repo)) not in manifest['files']:
   raise RuntimeError('build manifest omits compiled source; rebuild required: '+str(p))
 for name,wanted in manifest['files'].items():
  p=Path(name) if Path(name).is_absolute() else repo/name
  if hashlib.sha256(p.read_bytes()).hexdigest()!=wanted:
   raise RuntimeError('source/tool changed since build: '+str(p))
 fingerprint=hashlib.sha256(json.dumps(manifest['files'],sort_keys=True).encode()).hexdigest()
 if fingerprint!=manifest['fingerprint']:raise RuntimeError('build manifest fingerprint differs')
 if hashlib.sha256((out/'package-fault-harness').read_bytes()).hexdigest()!=manifest['binary_sha256']:
  raise RuntimeError('binary changed since build')
 return fingerprint

def build(repo,out,framework=None,nanopb=None,sanitize=True,boot_probe=False,factory=False):
 repo=Path(repo).resolve();out=Path(out).resolve();out.mkdir(parents=True,exist_ok=True)
 here=Path(__file__).resolve().parent
 home=Path(os.environ.get('PLATFORMIO_CORE_DIR',Path.home()/'.platformio'))
 framework=Path(framework or home/'packages/framework-arduinopico').resolve()
 nanopb=Path(nanopb or repo/'.pio/libdeps/glyph_mk6/Nanopb').resolve()
 version_header=framework/'cores/rp2040/RP2040Version.h'
 version=version_header.read_text()
 if tuple(int(re.search(r'#define ARDUINO_PICO_'+name+r'\s+(\d+)',version).group(1)) for name in ['MAJOR','MINOR','REVISION'])!=(3,6,3):raise ValueError('exact Arduino-Pico3.6.3 framework required')
 fw=framework/'libraries/LittleFS';deps=repo/'tools/fixtures/gp_config021_persisted_recovery/dependencies';gen=out/'generated';gen.mkdir(exist_ok=True)
 logs=[]
 def run(args):
  p=subprocess.run(list(map(str,args)),cwd=repo,capture_output=True,text=True);logs.append({'argv':list(map(str,args)),'stdout':p.stdout,'stderr':p.stderr,'exit':p.returncode})
  (out/'build-log.json').write_text(json.dumps(logs,indent=2)+'\n')
  if p.returncode:raise RuntimeError(p.stderr or p.stdout)
 schema=repo/'schema/haybox'
 for name in ['config','package']:
  run([sys.executable,'-m','grpc_tools.protoc','-I'+str(schema),'--descriptor_set_out='+str(gen/(name+'.pb')),schema/(name+'.proto')])
 run([sys.executable,nanopb/'generator/nanopb_generator.py','-I'+str(schema),'-D'+str(gen),gen/'config.pb',gen/'package.pb'])
 inc=[here/'include',repo/'.pio/libdeps/glyph_mk6/PacketIO/src',repo/'tools/fixtures/profile_store_config_persistence_host/include',repo/'tools/fixtures/gp_config021_persisted_recovery/include',gen,nanopb,repo/'include',repo/'HAL/pico/include',repo/'HAL/pico/src/core',repo/'config/glyph/common/include',repo/'config/glyph/glyph_mk6/include',fw/'lib/littlefs',deps]
 args=[x for p in inc for x in ['-I',str(p)]]
 flags=['-O1','-DARDUINO=1','-DFIRMWARE_NAME="host"','-DFIRMWARE_VERSION="host"','-DDEVICE_NAME="host"','-fshort-enums','-DGLYPH_PACKAGE_V1=1','-DGLYPH_CHECKED_STORAGE_TEST_MOUNT=1','-DLFS_NAME_MAX=32','-fno-omit-frame-pointer','-g']
 if boot_probe:
  from boot_probe import extract
  extract(repo,gen/'extracted_boot.inc')
  flags+=['-DGLYPH_BOOT_PROBE=1']
 if factory:
  source=repo/'config/glyph/common/include/glyph_overrides.hpp'
  text=source.read_text()
  hid=framework/'libraries/Adafruit_TinyUSB_Arduino/src/class/hid/hid.h'
  keycodes=''.join(line for line in hid.open() if line.startswith('#define HID_KEY_'))
  (gen/'factory_base.inc').write_text(keycodes+text[text.index('const Config default_config = {'):text.index('// clang-format on')])
  flags+=['-DGLYPH_FACTORY_PROBE=1']
  args+=['-I',str(repo/'config/factory'),'-I',str(repo/'lib/glyph-joybus-pio/include')]
 if sanitize:flags+=['-fsanitize=address,undefined']
 cc=os.environ.get('CC','cc');cxx=os.environ.get('CXX','c++');objects=[]
 cs=[nanopb/'pb_common.c',nanopb/'pb_decode.c',nanopb/'pb_encode.c',gen/'config.pb.c',gen/'package.pb.c',fw/'src/lfs.c',fw/'src/lfs_util.c']
 for i,src in enumerate(cs):
  obj=out/(str(i)+'-'+src.stem+'.o');run([cc,'-std=c11',*flags,*args,'-c',src,'-o',obj]);objects.append(obj)
 cpp=[here/'harness.cpp',repo/'src/core/profile_selection.cpp',repo/'HAL/pico/src/comms/ConfiguratorBackend.cpp',repo/'HAL/pico/src/core/Persistence.cpp',repo/'HAL/pico/src/core/GlyphPackageSourceReader.cpp',repo/'src/core/PackageNamespaceClassifier.cpp',repo/'src/core/PackageStorageFormat.cpp',repo/'HAL/pico/src/core/CheckedStorage.cpp',repo/'src/core/PackageStorageFence.cpp',deps/'pb_arduino.cpp',deps/'CRC32.cpp',repo/'src/modes/UltimateNativeProfile.cpp',repo/'src/core/ConfigWireValidator.cpp',repo/'src/core/config_validation.cpp',repo/'src/core/config_button_validation.cpp',repo/'src/core/config_usb_default_validation.cpp',repo/'src/core/config_rgb_target_validation.cpp',repo/'config/glyph/common/src/glyph_config_validation.cpp']
 if factory:
  cpp.append(repo/'src/core/config_utils.cpp')
  run([cxx,'-std=c++17',*flags,*args,'-I',here/'cdc',here/'cdc/test.cpp','-o',out/'cdc-probe'])
  run([out/'cdc-probe'])
 for p in cpp+cs:
  if not p.exists():raise FileNotFoundError(p)
 binary=out/'package-fault-harness';run([cxx,'-std=c++17',*flags,*args,*cpp,*objects,'-o',binary])
 files=set(cpp+cs+[version_header]) | package_admission_sources(repo)
 files.update(here.glob('*.py'))
 if factory:
  files.update([source,hid,gen/'factory_base.inc',repo/'config/factory/StarterProfiles.inc',here/'factory.hpp',
                here/'startup.hpp',repo/'HAL/pico/src/comms/backend_init.cpp',
                repo/'include/comms/BootJoybusDetection.hpp',gen/'extracted_backend.inc'])
  files.update((repo/'lib/glyph-joybus-pio/include').glob('*definitions.h'))
  files.update(p for p in (here/'cdc').rglob('*') if p.suffix in {'.cpp','.h'})
 if boot_probe:
  files.update([here/'boot_probe.hpp',gen/'extracted_boot.inc',repo/'config/glyph/common/src/config.cpp'])
 for base in [repo/'HAL/pico/src/comms',repo/'HAL/pico/include/comms',repo/'include/core',repo/'HAL/pico/include/core',schema,gen,nanopb,fw/'lib/littlefs']:
  files.update(p for p in base.glob('*') if p.is_file() and p.suffix in {'.h','.hpp','.proto','.options','.inc'})
 for base in [here/'include',repo/'.pio/libdeps/glyph_mk6/PacketIO/src']:
  files.update(p for p in base.rglob('*') if p.is_file() and p.suffix in {'.h','.hpp','.cpp','.c'})
 manifest={str(p.relative_to(repo)) if p.is_relative_to(repo) else str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(files)}
 fingerprint=hashlib.sha256(json.dumps(manifest,sort_keys=True).encode()).hexdigest()
 (out/'source-manifest.json').write_text(json.dumps({'fingerprint':fingerprint,'files':manifest,'binary_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),'sanitizers':sanitize,'python_version':sys.version,'compiler':subprocess.check_output([cxx,'--version'],text=True),'framework':str(framework),'nanopb':str(nanopb)},indent=2)+'\n')
 return binary
if __name__=='__main__':
 ap=argparse.ArgumentParser();ap.add_argument('--repo',required=True,type=Path);ap.add_argument('--out',required=True,type=Path);ap.add_argument('--framework',type=Path);ap.add_argument('--nanopb',type=Path);ap.add_argument('--no-sanitize',action='store_true');ap.add_argument('--boot-probe',action='store_true');a=ap.parse_args()
 print(build(a.repo,a.out,a.framework,a.nanopb,not a.no_sanitize,a.boot_probe))
