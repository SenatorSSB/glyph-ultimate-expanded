#pragma once
#include "comms/backend_init.hpp"
#include "comms/BootJoybusDetection.hpp"
#include "core/config_usb_default_validation.hpp"
#include "core/config_utils.hpp"

// Exercise the real routing logic. No USB descriptor, pin, clock or receiver
// is attached to these host-side tests.
namespace startup_test {
using test::need;
#include "extracted_backend.inc"

static CommunicationBackendId detected, initialized;
static unsigned probes;
static CommunicationBackendId detect(const Pinout &) { ++probes; return detected; }
static void init(CommunicationBackend *&, CommunicationBackendId id, InputState &,
                 InputSource **, size_t, Config &, const Pinout &) {
    need(profile_selection::SupportedRoute(id) || id==COMMS_BACKEND_CONFIGURATOR,
         "unexpected backend initialization");
    initialized=id;
}

static void boot(Config &config, InputState inputs, CommunicationBackendId receiver,
                 CommunicationBackendId expected, unsigned expected_probes, bool save=false) {
    detected=receiver;
    initialized=COMMS_BACKEND_UNSPECIFIED;
    probes=0;
    CommunicationBackend **backends=nullptr;
    Pinout pins{};
    backend_phase={};
    backend_phase.inputs={&backends,&inputs,nullptr,0,&config,&pins,
        get_backend_config_default,get_usb_backend_config_default,detect,nullptr,init};
    const auto action=PrepareBackendPhase();
    need(action==(save?BackendAction::Save:BackendAction::Ready),"unexpected boot write");
    need(probes==expected_probes && backend_phase.backend_id==expected,"receiver selection");
    need(backend_phase.failed==(expected==COMMS_BACKEND_UNSPECIFIED),"Retry visibility");
    need(initialized==(backend_phase.failed?COMMS_BACKEND_XINPUT:expected),"actual backend");
    for (unsigned i=0;i<3;++i) need(!host_watchdog.scratch[i],"one-shot selection retained");
    backend_phase={};
}

struct Receiver {
    uint64_t start_us=500000; // Earliest possible start after USB settling.
    unsigned time=0, arrival=UINT32_MAX, sends=0;
    bool available=true;
    uint64_t UptimeUs() const { return start_us+time; }
    bool Ready() const { return available; }
    void Wait(unsigned us) { time+=us; }
    void Reset() {}
    unsigned Receive(uint8_t *bytes,unsigned n,unsigned timeout) {
        if (time+timeout<arrival) { time+=timeout; return 0; }
        if (time<arrival) time=arrival;
        need(n==1,"unexpected handshake");
        bytes[0]=sends ? uint8_t(GamecubeCommand::ORIGIN) : uint8_t(GamecubeCommand::PROBE);
        return 1;
    }
    bool Send(const uint8_t *bytes,size_t n,unsigned) {
        need(n==sizeof(default_gc_status) && !std::memcmp(bytes,&default_gc_status,n),"GC status");
        ++sends;
        return true;
    }
};

int run() {
    Config config=factory_test::default_config;
    constexpr auto none=COMMS_BACKEND_UNSPECIFIED, usb=COMMS_BACKEND_XINPUT;
    constexpr auto gc=COMMS_BACKEND_GAMECUBE, editor=COMMS_BACKEND_CONFIGURATOR;
    InputState held{};
    held.lt1=true;
    boot(config,held,usb,usb,1);
    held.lt1=false; held.lt2=true;
    boot(config,held,gc,gc,1);
    held.lt1=true;
    boot(config,held,none,none,1);
    held.rt2=true;
    boot(config,held,none,editor,0);
    held={}; held.rf2=true;
    boot(config,held,none,COMMS_BACKEND_NINTENDO_SWITCH,0);
    held={}; held.rf3=true;
    boot(config,held,none,COMMS_BACKEND_DINPUT,0);

    host_watchdog_reboot=true;
    host_watchdog.scratch[0]=8; // menu Configurator, even if a USB shortcut is held
    boot(config,held,none,editor,0);
    boot(config,{},usb,usb,1); // serial restart
    host_watchdog.scratch[0]=7; // stale SNES override
    boot(config,{},none,none,1);
    host_watchdog.scratch[0]=8; host_watchdog.scratch[1]=1; // unchecked row request
    boot(config,{},gc,gc,1);
    need(!std::memcmp(&config,&factory_test::default_config,sizeof(config)),"boot changed settings");
    host_watchdog.scratch[0]=3; // explicit USB selection remains a persistent choice
    boot(config,{},none,COMMS_BACKEND_NINTENDO_SWITCH,0,true);
    boot(config,{},usb,COMMS_BACKEND_NINTENDO_SWITCH,1);
    config.communication_backend_configs[2].default_mode_config=1;
    config.game_mode_configs_count=1;
    host_watchdog.scratch[0]=3; host_watchdog.scratch[1]=1;
    host_watchdog.scratch[2]=kCommittedModeDestination;
    boot(config,held,gc,COMMS_BACKEND_NINTENDO_SWITCH,0);
    config.default_usb_backend_config=8;
    boot(config,{},usb,usb,1);
    need(config.default_usb_backend_config==8,"implicit write to invalid USB selection");

    // Times are relative to the end of USB settling, not power-on.
    for (unsigned delay : {0u,100000u,850000u,1000000u,1290000u}) {
        Receiver io;
        io.arrival=delay;
        need(boot_joybus::DetectGamecubeOrUsb(io,[]{return false;}) && io.sends==1 &&
             io.time==delay+4,"GC probe and origin");
        Receiver pc;
        need(!boot_joybus::DetectGamecubeOrUsb(pc,[&]{return pc.time>=delay;}) &&
             pc.time>=delay && pc.time<=delay+100000 && (delay || !pc.time),"late USB");
    }
    // At 2.5 s the probe lands on the last attempt of a window. The
    // following window must still service the origin request.
    Receiver late;
    late.arrival=2000000;
    need(boot_joybus::DetectGamecubeOrUsb(late,[]{return false;}) &&
         late.sends==1 && late.UptimeUs()==2500004,"short boot missed late GameCube");
    for (bool available : {false,true}) {
        Receiver pc;
        pc.available=available;
        need(!boot_joybus::DetectGamecubeOrUsb(pc,[&]{return pc.UptimeUs()>=2500000;}) &&
             pc.UptimeUs()==2500000,"short boot missed late USB");
        Receiver silent;
        silent.available=available;
        need(!boot_joybus::DetectGamecubeOrUsb(silent,[]{return false;}) &&
             silent.UptimeUs()==2600000,"short boot silent budget");
        silent.start_us=4000000;
        silent.time=0;
        need(!boot_joybus::DetectGamecubeOrUsb(silent,[]{return false;}) &&
             silent.time==1300000,"long boot silent budget");
    }
    struct Noise : Receiver {
        unsigned attempts=0;
        unsigned Receive(uint8_t *bytes,unsigned,unsigned) {
            ++attempts;
            bytes[0]=0x7f;
            return 1;
        }
    } noise;
    need(!boot_joybus::DetectGamecubeOrUsb(noise,[]{return false;}) &&
         noise.attempts==260,"unexpected commands must exhaust a finite budget");
    return 0;
}
} // namespace startup_test
